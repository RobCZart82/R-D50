"""Read-only checks for the private R-D50 Checkpoint input."""
import hashlib
from pathlib import Path

if __package__:
    from . import check
    from .prepare_checkpoint import header, input_path
else:
    import check
    from prepare_checkpoint import header, input_path


HEADER_SIZE = len(header(1, 0, 1))


def read_input():
    size = HEADER_SIZE + sum(length for _, length, _ in check.expected)
    try:
        path = input_path(Path.home())
        if not path.is_file():
            raise ValueError('Checkpoint unavailable')
        with path.open('rb') as stream:
            data = stream.read(size + 1)
    except OSError:
        raise ValueError('Checkpoint unavailable') from None
    if len(data) != size:
        raise ValueError('Incorrect checkpoint size')

    first = int.from_bytes(data[9:12], 'little')
    length = int.from_bytes(data[12:15], 'little')
    config = header(data[8], first, length, next_store=data.startswith(b'RD50GAT1'))
    if config != data[:HEADER_SIZE]:
        raise ValueError('Unknown checkpoint format')

    offset = HEADER_SIZE
    for tag, length, digest in check.expected:
        chip = memoryview(data)[offset:offset+length]
        if hashlib.sha1(chip).hexdigest() != digest:
            raise ValueError(f'Incorrect {tag} identity')
        offset += length
    return data
