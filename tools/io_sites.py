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


def f8_sequences(image):
    """Match five consecutive stores with optional MOV A,#byte before each.

    Start at the first store, so its incoming A remains unknown. Never
    infer execution, a register's purpose, or an instruction before entry.
    """
    for start, direction, _ in sites(image, {0xf800}):
        if direction != "write":
            continue
        end = 0xc000 if start < 0xc000 else len(image)
        cursor = start + 4
        values = [None]
        for low in range(1, 5):
            literal = None
            if cursor + 2 <= end and image[cursor] == 0xb9:
                literal = image[cursor + 1]
                cursor += 2
            if (cursor + 4 > end or
                    image[cursor:cursor + 4] != bytes([9, 0xf1, low, 0xf8])):
                break
            values.append(values[-1] if literal is None else literal)
            cursor += 4
        else:
            yield start, tuple(values)


if __name__ == "__main__":
    import sys
    firmware = load(sys.argv[1])[8192:73728]
    for offset, direction, address in sites(firmware, {0xf9bf, 0xf800}):
        print(f"candidate IC22={offset:04x} {direction} {address:04x}")
    for start, values in f8_sequences(firmware):
        pattern = " ".join("??" if v is None else f"{v:02x}" for v in values)
        print(f"candidate F800-F804 IC22={start:04x} values={pattern}")
