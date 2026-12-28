"""Convert local JUMAN CSV to compact records for the four-character scorer."""
import csv
import struct
import sys
from precision.lex import classify


def convert(path, out):
    forms = {}
    with open(path, encoding="utf-8") as src:
        for row in csv.reader(src):
            if len(row) >= 10 and 1 <= len(row[0]) <= 4:
                forms.setdefault(row[0], classify(row))
    for word, pos in forms.items():
        out.write(struct.pack("<6I", len(word), pos, *map(ord, word), *[0]*(4-len(word))))


if __name__ == "__main__":
    convert(sys.argv[1], sys.stdout.buffer)
