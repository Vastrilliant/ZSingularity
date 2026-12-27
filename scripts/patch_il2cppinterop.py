import sys


def blob(text):
    data = text.encode("utf-16-le") + b"\x00"
    return bytes([len(data)]) + data


def main(path):
    old = blob("UserAssembly.dll")
    new = blob("UnityFramework")
    new += b"\x00" * (len(old) - len(new))
    with open(path, "rb") as handle:
        content = handle.read()
    if content.count(old) == 1:
        with open(path, "wb") as handle:
            handle.write(content.replace(old, new))
        print("patched " + path)
    elif content.count(new) == 1:
        print("already patched " + path)
    else:
        sys.exit("module name not found in " + path)


if __name__ == "__main__":
    main(sys.argv[1])
