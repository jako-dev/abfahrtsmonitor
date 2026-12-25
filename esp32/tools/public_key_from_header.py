#!/usr/bin/env python3
"""Print the PEM public key stored in update_key.h.

Used by the release workflow to check that the signing key and the key
compiled into the firmware belong together.
"""
import re
import sys


def main() -> int:
    text = open(sys.argv[1], encoding="utf-8").read()
    # Join the C string literals of the definition and undo the \n escapes.
    definition = text[text.index("UPDATE_PUBLIC_KEY_PEM"):]
    literals = re.findall(r'"((?:[^"\\]|\\.)*)"', definition)
    pem = "".join(literals).replace("\\n", "\n")
    if "BEGIN PUBLIC KEY" not in pem:
        print("no public key in header", file=sys.stderr)
        return 1
    sys.stdout.write(pem if pem.endswith("\n") else pem + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
