// Breakpoint protocol from StikDebug's universal.js: https://github.com/StikDebug/StikDebug
const BRK = 0xd43e01a0n;
const MAGIC = 0x5a534a32n;
const ENTRY = 32;
const CHUNK = 64;

function le(value) {
    let out = "";
    for (let i = 0n; i < 8n; i++) out += ((value >> (i * 8n)) & 0xffn).toString(16).padStart(2, "0");
    return out;
}

function fromLe(hex) {
    let value = 0n;
    for (let i = hex.length - 2; i >= 0; i -= 2) value = (value << 8n) | BigInt("0x" + hex.substr(i, 2));
    return value;
}

function register(reply, name) {
    const match = reply.match(new RegExp("(?:^T[0-9a-fA-F]{2}|;)" + name + ":([0-9a-fA-F]{16});"));
    return match ? fromLe(match[1]) : null;
}

function setRegister(tid, name, value) {
    send_command(`P${name}=${le(value)};thread:${tid};`);
}

function patchBatch(table, count) {
    let done = 0;
    while (done < count) {
        const size = Math.min(CHUNK, count - done);
        const data = send_command(`m${(table + BigInt(done * ENTRY)).toString(16)},${(size * ENTRY).toString(16)}`);
        if (data.length !== size * ENTRY * 2) break;
        for (let i = 0; i < size; i++) {
            const entry = data.substr(i * ENTRY * 2, ENTRY * 2);
            const target = fromLe(entry.substr(0, 16));
            const length = Number(fromLe(entry.substr(16, 8)));
            const result = send_command(`M${target.toString(16)},${length.toString(16)}:${entry.substr(32, length * 2)}`);
            if (result !== "OK") {
                log(`zsil-jit: patch 0x${target.toString(16)} -> ${result}`);
                return done;
            }
            done++;
        }
    }
    return done;
}

function main() {
    const pid = get_pid();
    log(`zsil-jit: attaching to ${pid}`);
    send_command(`vAttach;${pid.toString(16)}`);
    let reply = send_command("c");
    while (reply && reply[0] === "T") {
        const signal = reply.substr(1, 2);
        const thread = reply.match(/thread:([0-9a-fA-F]+);/);
        const pc = register(reply, "20");
        if (!thread || pc === null) {
            log(`zsil-jit: unreadable stop ${reply}`);
            break;
        }
        const tid = thread[1];
        const word = send_command(`m${pc.toString(16)},4`);
        if (!/^[0-9a-fA-F]{8}$/.test(word) || fromLe(word) !== BRK) {
            reply = send_command(`vCont;S${signal}:${tid};c`);
            continue;
        }
        const command = register(reply, "10");
        const x0 = register(reply, "00");
        const x1 = register(reply, "01");
        const x2 = register(reply, "02");
        setRegister(tid, "20", pc + 4n);
        if (command === 0n) {
            log("zsil-jit: detaching");
            send_command("D");
            return;
        }
        if (command === 1n) {
            let address = x0;
            if (address === 0n) address = BigInt("0x" + send_command(`_M${x1.toString(16)},rx`));
            prepare_memory_region(address, x1);
            setRegister(tid, "0", address);
            setRegister(tid, "1", MAGIC);
        } else if (command === 90n) {
            const bytes = send_command(`m${x1.toString(16)},${x2.toString(16)}`);
            const result = send_command(`M${x0.toString(16)},${x2.toString(16)}:${bytes}`);
            log(`zsil-jit: patch 0x${x0.toString(16)} ${bytes} -> ${result}`);
            setRegister(tid, "0", result === "OK" ? 1n : 0n);
        } else if (command === 91n) {
            const done = patchBatch(x0, Number(x1));
            log(`zsil-jit: patched ${done} of ${x1} sites`);
            setRegister(tid, "0", BigInt(done));
        }
        reply = send_command("c");
    }
    log(`zsil-jit: stopped with ${reply}`);
}

main();
