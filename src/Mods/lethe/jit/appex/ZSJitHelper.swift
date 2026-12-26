// SPDX-License-Identifier: GPL-3.0-or-later
// Based on Madeira's MadeiraJITHelper.swift and JITBuiltInMessages.swift
// (https://github.com/willfaust/madeira, commit d7b30a32968c794f43ca5c8e3c249404b272703e).
// RSD port selection follows Henge's HengeJITHelper.swift (https://github.com/Leviidev/Henge).

import Foundation
import os
#if !targetEnvironment(simulator)
import StikJIT
#endif

struct ZSJitRequest: Codable, Sendable {
    static let itemKey = "zsjit-request"

    let operation: String
    let targetPID: Int32?
    let pairingData: Data?
    let scriptBase64: String?
    let rsdPort: UInt16?
    let rsdPorts: [UInt16]?
    let deviceAddress: String?

    struct Response: Codable, Sendable {
        static let responseKey = "zsjit-response"
        let success: Bool
        let message: String
        let txmPresent: Bool?
    }
}

private enum ZSJitHelperWork {
    static let queue = DispatchQueue(label: "com.zsingularity.jit-helper")

    static func works(_ port: UInt16, pairingFile: URL, configuration: StikJIT.Configuration) -> Bool {
        var probe = configuration
        probe.rsdPort = port
        probe.connectionTimeout = 2
        let result = try? StikJIT.isDDIMounted(pairingFile: pairingFile, configuration: probe)
        NSLog("[ZSJitHelper] port %u works=%d", port, result != nil ? 1 : 0)
        return result != nil
    }

    static func handle(_ request: ZSJitRequest) -> ZSJitRequest.Response {
        let manager = FileManager.default
        let root = manager.urls(for: .libraryDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("StikJIT", isDirectory: true)
        let paths = DDIPaths.default(in: root)

        guard let pairingData = request.pairingData, !pairingData.isEmpty else {
            return .init(success: false, message: "No pairing data was provided.", txmPresent: StikJIT.isTXMPresent)
        }
        do {
            try manager.createDirectory(at: root, withIntermediateDirectories: true)
            let pairingURL = root.appendingPathComponent("pairingFile-\(UUID().uuidString).plist")
            try pairingData.write(to: pairingURL, options: .atomic)
            defer { try? manager.removeItem(at: pairingURL) }

            let initialPort = request.rsdPort ?? 49152
            var configuration = StikJIT.Configuration(deviceAddress: request.deviceAddress ?? "10.7.0.1",
                                                      rsdPort: initialPort,
                                                      automaticallyDiscoverRSDPort: false)
            var portNote = ""

            var candidates: [UInt16] = []
            for port in ([request.rsdPort].compactMap { $0 } + (request.rsdPorts ?? [])) {
                if port != 0 && !candidates.contains(port) { candidates.append(port) }
            }
            var chosen: UInt16?
            for port in candidates {
                if works(port, pairingFile: pairingURL, configuration: configuration) { chosen = port; break }
            }
            if chosen == nil {
                let lookup = RSDPortResolver.resolve()
                NSLog("[ZSJitHelper] RemotePairing port lookup: %@", lookup.detail)
                portNote += " [lookup: \(lookup.detail)]"
                if let port = lookup.port, works(port, pairingFile: pairingURL, configuration: configuration) {
                    chosen = port
                }
            }
            if chosen == nil {
                let open = RSDPortScanner.openPorts(host: configuration.deviceAddress)
                NSLog("[ZSJitHelper] open ports: %@", open.map(String.init).joined(separator: ","))
                portNote += " [open ports: \(open.map(String.init).joined(separator: ","))]"
                for port in open where works(port, pairingFile: pairingURL, configuration: configuration) {
                    chosen = port
                    break
                }
            }
            if let chosen {
                configuration.rsdPort = chosen
                portNote += " [port: \(chosen)]"
            } else {
                configuration.automaticallyDiscoverRSDPort = initialPort == 49152
                portNote += " [no working RemotePairing port, keeping \(configuration.rsdPort)]"
            }
            NSLog("[ZSJitHelper] operation=%@ address=%@ port=%d%@", request.operation, configuration.deviceAddress,
                  Int(configuration.rsdPort), portNote)

            if request.operation == "prepare" {
                let readiness = StikJIT.prepareDevice(pairingFile: pairingURL, paths: paths, configuration: configuration,
                                                       progress: { NSLog("[ZSJitHelper] prepare: %@", String(describing: $0)) })
                switch readiness {
                case .ready(let security):
                    return .init(success: true, message: "Developer Disk Image is ready." + portNote,
                                 txmPresent: security.isTXMPresent)
                case .unreachable(let reason), .preparationFailed(let reason):
                    return .init(success: false, message: reason + portNote, txmPresent: StikJIT.isTXMPresent)
                @unknown default:
                    return .init(success: false, message: "Unknown preparation state." + portNote,
                                 txmPresent: StikJIT.isTXMPresent)
                }
            }

            guard request.operation == "enable",
                  let targetPID = request.targetPID,
                  let scriptBase64 = request.scriptBase64,
                  !scriptBase64.isEmpty else {
                return .init(success: false, message: "Invalid request operation or arguments." + portNote,
                             txmPresent: StikJIT.isTXMPresent)
            }

            try StikJIT.enableJIT(targetPID: targetPID,
                                   pairingFile: pairingURL,
                                   ddiPaths: paths,
                                   configuration: configuration,
                                   script: .customBase64(scriptBase64),
                                   forceScript: true,
                                   preparationProgress: { NSLog("[ZSJitHelper] prepare: %@", String(describing: $0)) },
                                   progress: { NSLog("[ZSJitHelper] %@", $0) })
            return .init(success: true, message: "Debugger detached." + portNote, txmPresent: StikJIT.isTXMPresent)
        } catch {
            NSLog("[ZSJitHelper] failed: %@", error.localizedDescription)
            return .init(success: false, message: error.localizedDescription, txmPresent: StikJIT.isTXMPresent)
        }
    }
}

@objc(ZSJitHelperHandler)
final class ZSJitHelperHandler: NSObject, NSExtensionRequestHandling {
    func beginRequest(with context: NSExtensionContext) {
        let info = (context.inputItems.first as? NSExtensionItem)?.userInfo
        let payload = info?[ZSJitRequest.itemKey] as? Data
        ZSJitHelperWork.queue.async {
            let response: ZSJitRequest.Response
            if let payload, let request = try? JSONDecoder().decode(ZSJitRequest.self, from: payload) {
                response = ZSJitHelperWork.handle(request)
            } else {
                response = .init(success: false, message: "The JIT helper received no valid request.", txmPresent: nil)
            }
            let item = NSExtensionItem()
            item.userInfo = [ZSJitRequest.Response.responseKey: (try? JSONEncoder().encode(response)) ?? Data()]
            context.completeRequest(returningItems: [item], completionHandler: nil)
        }
    }
}
