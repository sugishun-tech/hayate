#!/usr/bin/env python3
"""Build the two additional Hayate bundles from pinned local inputs, offline."""
import argparse
from collections import defaultdict
import csv
from hashlib import sha256
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
SOURCES = {
    "ja_gsd-ud-train.conllu": "99f67fd88257e7cfe81d81c4b8ee98aff85fc22bb525d907475a2856c8cfa9f3",
    "ja_gsd-ud-dev.conllu": "18d266e29336ef619787a928d89d20f2e64188be70d5b37829e3aadc5bb6b841",
    "lex.csv": "c53edb5178aae9f5ccce73104284e1891aa3e6c403acfdcccba802e6850d2cf5",
}
KANA = str.maketrans({c: c-96 for c in range(0x30a1, 0x30f7)})
IPA = {"補助記号": "記号", "形状詞": "名詞", "代名詞": "名詞", "接頭辞": "接頭詞", "接尾辞": "名詞"}


def digest(path):
    h = sha256()
    with path.open('rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def pinned(path):
    if digest(path) != SOURCES[path.name]:
        raise ValueError(f"Unexpected input: {path}")
    return path


def sentences(path):
    sent = []
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            if line.startswith("#"):
                continue
            if not line.strip():
                if sent:
                    yield sent
                    sent = []
                continue
            idx, word, lemma, _, xpos, _, _, _, _, misc = line.rstrip("\n").split("\t")
            if not idx.isdecimal():
                continue  # no MWT ranges or empty nodes in the pinned releases
            info = misc.partition("UnidicInfo=")[2].partition("|")[0].split(",")
            # GSD r2.19 stores surface pronunciation at index 4. Commas in
            # punctuation tokens make this list ambiguous; ignore such fields.
            kana = info[4] if len(info) == 10 else ""
            sent.append((word, xpos, lemma, kana))
    if sent:
        yield sent


def minor(row):
    """Retain distinctions used by the shared recognizer and POS filters."""
    if row[4] == '名詞':
        if row[5] == '固有名詞':
            return {'地域': '地名', '人名': '人名', '地名': '地名', '組織': '組織名'}.get(row[6], '固有名詞')
        if row[5] in ('数', '数詞'):
            return '数詞'
        if row[5] == 'サ変接続' or row[6] == 'サ変可能':
            return 'サ変名詞'
        if row[5] in ('一般', '普通名詞'):
            return '普通名詞'
    return row[5]


def dictionary(name, paths, dest, wanted):
    candidates = defaultdict(list)
    uni = name == 'unidic'
    with dest.open("w", encoding="utf-8") as output:
        for path in paths:
            with path.open(encoding="utf-8" if uni else "euc_jp", newline="") as source:
                for row in csv.reader(source):
                    if len(row) != (21 if uni else 13):
                        raise ValueError(f"unexpected dictionary columns in {path}")
                    word, cost = row[0], int(row[3])
                    if not word or word.isspace():
                        continue
                    # Keep the orthographic base, rather than normalizing e.g.
                    # kana to an unrelated written variant of the same lexeme.
                    lemma, reading = (row[14], row[13]) if uni else (row[10], row[11])
                    attrs = (row[4], minor(row), row[8], row[9], lemma or word,
                             (reading or "*").translate(KANA))
                    if any(c in field for field in (word, *attrs) for c in ",\t\n\r\0"):
                        raise ValueError(f"unsupported character in {path}: {word!r}")
                    output.write(f"{word},0,0,{cost}," + ",".join(attrs) + ",*\n")
                    if word in wanted:
                        xpos = "-".join(p for p in row[4:9] if p != "*")
                        pron = row[13] if uni else row[12]
                        candidates[word].append((cost, xpos, attrs, row[11] if uni else lemma, pron))
    return candidates


def select(item, entries, uni):
    word, xpos, lemma, reading = item
    pos = xpos.split("-")[0]
    if not uni:
        pos = IPA.get(pos, pos)
    if not entries:
        # Unseen forms contribute context but are not added as dictionary words.
        return (pos, "*", "*", "*", "*", "*")
    def rank(entry):
        cost, label, attr, lexeme, pron = entry
        return (attr[0] == pos, label == xpos, lemma in (lexeme, attr[4]),
                bool(reading) and pron == reading, -cost)
    return max(entries, key=rank)[2]


def build(args, name, splits):
    uni = name == "unidic"
    sources = [pinned(args.unidic / "lex.csv")] if uni else sorted((ROOT / "vendor/ipadic").glob("*.csv"))
    if not sources:
        raise ValueError("IPADIC CSV files missing")
    out = args.output / name
    out.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=out) as temp:
        work = Path(temp)
        wanted = {row[0] for sent in sentences(splits["train"]) for row in sent}
        vocab = dictionary(name, sources, work/"dict", wanted)
        for split, path in splits.items():
            with (work/(split + ".JAG")).open("w", encoding="utf-8") as stream:
                for sent in sentences(path):
                    for item in sent:
                        attr = select(item, vocab.get(item[0]), uni)
                        stream.write(item[0] + "\t" + ",".join(attr) + "\n")
                    stream.write("EOS\n")
        del wanted, vocab
        subprocess.run([sys.executable, ROOT/"precision/train.py", work, "--work", work/"refine",
                        "-o", work/"refine.bin", *(["--short-units"] if uni else [])], check=True)
        subprocess.run([sys.executable, ROOT/"tags/train.py", work/"dict", work/"train.JAG",
                        work/"tags.bin"], check=True)
        files = ["refine.bin", "tags.bin"]
        (work/"SHA256SUMS").write_text("".join(f"{digest(work/f)}  {f}\n" for f in files), encoding="ascii")
        for file in [*files, "SHA256SUMS"]:
            (work/file).replace(out/file)
        print(name, (out/"SHA256SUMS").read_text(), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ud", type=Path, required=True, help="UD_Japanese-GSD r2.19 directory")
    parser.add_argument("--unidic", type=Path, help="directory of UniDic 2.1.2 lex.csv")
    parser.add_argument("--output", type=Path, default=ROOT/"build/ud-models")
    parser.add_argument("--model", choices=("ipadic", "unidic", "both"), default="both")
    args = parser.parse_args()
    if args.model != "ipadic" and not args.unidic:
        parser.error("--unidic is required when building the UniDic pair")
    # Test data are deliberately not opened here, including for input validation.
    splits = {s: pinned(args.ud / f"ja_gsd-ud-{s}.conllu") for s in ("train", "dev")}
    for name in ("ipadic", "unidic"):
        if args.model in ("both", name):
            build(args, name, splits)


if __name__ == "__main__":
    main()
