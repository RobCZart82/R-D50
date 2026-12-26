"""Find candidate absolute MOV sites in IC22. Data may also match."""
if __package__:
    from .check import load
else:
    from check import load


def sites(image, targets):
    if len(image) != 65536:
        raise ValueError("Expected 64 KiB IC22")
    for offset in range(0x2000, len(image) - 3):
        if image[offset] != 9 or image[offset+1] not in (0xf0, 0xf1):
            continue
        if offset < 0xc000 <= offset + 3:
            continue  # Noncontiguous ROM banks.
        address = image[offset+2] | image[offset+3] << 8
        if address in targets:
            direction = "read" if image[offset+1] == 0xf0 else "write"
            yield offset, direction, address


if __name__ == "__main__":
    import sys
    firmware = load(sys.argv[1])[8192:73728]
    for offset, direction, address in sites(firmware, {0xf9bf, 0xf800}):
        print(f"candidate IC22={offset:04x} {direction} {address:04x}")
