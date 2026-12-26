// SPDX-License-Identifier: GPL-3.0-or-later
// Based on Madeira's MadeiraJITHelper.swift and JITBuiltInMessages.swift
// (https://github.com/willfaust/madeira, commit d7b30a32968c794f43ca5c8e3c249404b272703e).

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

            let configuration = StikJIT.Configuration(deviceAddress: request.deviceAddress ?? "10.7.0.1",
                                                      rsdPort: request.rsdPort ?? 49152)
            NSLog("[ZSJitHelper] operation=%@ address=%@ port=%d", request.operation, configuration.deviceAddress, Int(configuration.rsdPort))

            if request.operation == "prepare" {
                let readiness = StikJIT.prepareDevice(pairingFile: pairingURL, paths: paths, configuration: configuration,
                                                       progress: { NSLog("[ZSJitHelper] prepare: %@", String(describing: $0)) })
                switch readiness {
                case .ready(let security):
                    return .init(success: true, message: "Developer Disk Image is ready.", txmPresent: security.isTXMPresent)
                case .unreachable(let reason), .preparationFailed(let reason):
                    return .init(success: false, message: reason, txmPresent: StikJIT.isTXMPresent)
                @unknown default:
                    return .init(success: false, message: "Unknown preparation state.", txmPresent: StikJIT.isTXMPresent)
                }
            }

            guard request.operation == "enable",
                  let targetPID = request.targetPID,
                  let scriptBase64 = request.scriptBase64,
                  !scriptBase64.isEmpty else {
                return .init(success: false, message: "Invalid request operation or arguments.", txmPresent: StikJIT.isTXMPresent)
            }

            try StikJIT.enableJIT(targetPID: targetPID,
                                   pairingFile: pairingURL,
                                   ddiPaths: paths,
                                   configuration: configuration,
                                   script: .customBase64(scriptBase64),
                                   forceScript: true,
                                   preparationProgress: { NSLog("[ZSJitHelper] prepare: %@", String(describing: $0)) },
                                   progress: { NSLog("[ZSJitHelper] %@", $0) })
            return .init(success: true, message: "Debugger detached.", txmPresent: StikJIT.isTXMPresent)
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
