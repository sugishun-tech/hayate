"""自作注釈との一致を測る。分母が空の率は null。

内部境界は、前後とも空白でない文字間の位置だけを数える。区間は UTF-8
バイト位置で完全一致させる。属性は分割込みと区間一致条件付きの両方を集計する。
読みは片仮名を平仮名にそろえ、正解が * の場合は採点しない。文全体一致は分割と
品詞・原形・採点対象の読みが一致した場合。活用と未知フラグは含めない。
"""
from contextlib import ExitStack
import argparse
from collections import Counter, defaultdict
import csv
import hashlib
import json
import os
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FIELDS = ("pos", "lemma", "reading")
KANA = str.maketrans({n: n - 0x60 for n in range(0x30A1, 0x30F7)})
PROBE = "す" + "も" * 7 + "のうち"


def index_tokens(text, rows):
    """出現順、区間、逆変換、非空白文字の網羅を検査する。空白語は無視。"""
    raw = text.encode()
    end = 0
    spans = {}
    for row in rows:
        start = row.get("start")
        if start is None:
            start = raw.index(row["surface"].encode(), end)
        stop = row.get("end")
        if stop is None:
            stop = start + len(row["surface"].encode())
        if not end <= start < stop <= len(raw) or raw[end:start].decode().strip():
            raise ValueError(f"invalid span {start, stop} after {end} in {text!r}")
        surface = raw[start:stop].decode()
        if row.get("surface", surface) != surface:
            raise ValueError(f"wrong surface {surface!r} in {text!r}")
        end = stop
        if not surface.isspace():
            spans[start, stop] = dict(row, surface=surface)
    if raw[end:].decode().strip():
        raise ValueError(f"uncovered suffix at {end} in {text!r}")
    return spans


def dataset(path):
    seen = set()
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not line or line.startswith("#"):
            continue
        try:
            genre, text, spec = line.split("\t")
            if text in seen or not text.strip() or not spec:
                raise ValueError("empty or duplicate example")
            seen.add(text)
            rows = []
            for token in spec.split():
                surface, pos, reading, *base = token.split("|")
                if len(base) > 1 or not all([surface, pos, reading, *base]):
                    raise ValueError(token)
                rows.append(dict(surface=surface, pos=pos, reading=reading,
                                 lemma=base[0] if base else surface))
            gold = index_tokens(text, rows)
        except ValueError as ex:
            raise ValueError(f"{path}:{n}: {ex}") from ex
        yield genre, text, gold
    if not seen:
        raise ValueError(f"no examples in {path}")


def reference():
    # Optional benchmark-only adapter. Not imported by the analyzer or the normal test path.
    import MeCab
    if os.getenv("MECAB_DIC"):
        path = Path(os.environ["MECAB_DIC"]).resolve()
        tagger = MeCab.Tagger(f'-r /dev/null -d "{path}"')
    else:
        import ipadic
        tagger = MeCab.Tagger(ipadic.MECAB_ARGS)
    info = tagger.dictionary_info()
    if not info or info.charset.lower().replace("-", "") != "utf8":
        raise ValueError("need a UTF-8 MeCab IPADIC dictionary")
    directory = Path(info.filename).parent
    digests = {}
    for name in ("sys.dic", "unk.dic", "matrix.bin", "char.bin"):
        checksum = hashlib.sha256()
        with (directory / name).open("rb") as source:
            for block in iter(lambda: source.read(1024 * 1024), b""):
                checksum.update(block)
        digests[name] = checksum.hexdigest()

    def mecab(text):
        node = tagger.parseToNode(text)
        while node:
            if node.stat in (MeCab.MECAB_NOR_NODE, MeCab.MECAB_UNK_NODE):
                attrs = next(csv.reader([node.feature])) + ["*"] * 9
                yield dict(surface=node.surface, pos=attrs[0], reading=attrs[7],
                           ctype=attrs[4], cform=attrs[5],
                           lemma=node.surface if attrs[6] == "*" else attrs[6],
                           unknown=node.stat == MeCab.MECAB_UNK_NODE)
            node = node.next

    return mecab, dict(version=MeCab.VERSION, source="MECAB_DIC" if os.getenv("MECAB_DIC")
                      else "ipadic.MECAB_ARGS", sha256=digests)


def equivalent(field, left, right):
    if field == "reading":
        return left.translate(KANA) == right.translate(KANA)
    return left == right


def compare(analyze, errors):
    """同じ文書を MeCab と照合。正解率と区別し、区間ごと完全に一致した文書数を返す。"""
    mecab, reference_info = reference()
    fields = FIELDS + ("unknown", "ctype", "cform")
    report = {}
    texts = {name: [text for _, text, _ in dataset(ROOT / "tests" / name)]
             for name in ("gold.tsv", "gold_holdout.tsv")}
    texts["mixed9"] = [text for file in sorted((ROOT / "bench/data").glob("*.txt"))
                       for text in file.read_text(encoding="utf-8").splitlines()]
    for name, docs in texts.items():
        counts = Counter()
        mismatches = []
        for text in docs:
            left = index_tokens(text, analyze(text))
            right = index_tokens(text, mecab(text))
            same = left.keys() == right.keys()
            counts["spans"] += int(same)
            complete = same
            for field in fields:
                match = same and all(equivalent(field, row[field], right[k][field]) for k, row in left.items())
                counts["spans_and_" + field] += int(match)
                complete &= match
            counts["all"] += int(complete)
            if errors and not complete:
                mismatches.append(dict(text=text, hayate=list(left.values()), mecab=list(right.values())))
        report[name] = dict(documents=len(docs), identical_documents=dict(counts))
        if errors:
            report[name]["mismatches"] = mismatches
    return dict(reference=reference_info, fields=fields, corpora=report)


def score(text, gold, pred, tags=True):
    valid = set()
    offset = 0
    for left, right in zip(text, text[1:]):
        offset += len(left.encode())
        if not left.isspace() and not right.isspace():
            valid.add(offset)
    g = {end for _, end in gold} & valid
    p = {end for _, end in pred} & valid
    common = gold.keys() & pred.keys()
    same = gold.keys() == pred.keys()
    cnt = Counter(documents=1, gold_tokens=len(gold), predicted_tokens=len(pred),
                  matched_tokens=len(common), gold_boundaries=len(g), predicted_boundaries=len(p),
                  matched_boundaries=len(g & p), segmented_documents=int(same))
    if tags:
        complete = same
        for field in FIELDS:
            labelled = {k for k, row in gold.items() if row[field] != "*"}
            aligned = common & labelled
            hits = sum(equivalent(field, gold[k][field], pred[k][field]) for k in aligned)
            cnt[field + "_gold"] = len(labelled)
            cnt[field + "_aligned"] = len(aligned)
            cnt[field + "_correct"] = hits
            complete &= hits == len(labelled)
        cnt["exact_documents"] = int(complete)
    return cnt


def metrics(cnt):
    def rate(n, d):
        return round(n / d, 8) if d else None
    h, g, p = (cnt[k + "_boundaries"] for k in ("matched", "gold", "predicted"))
    result = dict(boundary_precision=rate(h, p), boundary_recall=rate(h, g),
                  boundary_f1=rate(2 * h, p + g),
                  sentence_segmentation=rate(cnt["segmented_documents"], cnt["documents"]),
                  word_f1=rate(2 * cnt["matched_tokens"], cnt["gold_tokens"] + cnt["predicted_tokens"]),
                  sentence_exact=rate(cnt["exact_documents"], cnt["documents"]))
    for field in FIELDS:
        for denom, suffix in [("_gold", "_accuracy"), ("_aligned", "_given_span")]:
            result[field + suffix] = rate(cnt[field + "_correct"], cnt[field + denom])
    result["counts"] = dict(sorted(cnt.items()))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("gold", type=Path, nargs="?")
    engine = parser.add_mutually_exclusive_group()
    engine.add_argument("--mecab", action="store_true",
                        help="requires mecab-python3 and a UTF-8 IPADIC (MECAB_DIC or ipadic)")
    engine.add_argument("--compare", action="store_true", help="compare hayate with MeCab on both gold sets and mixed9")
    parser.add_argument("--by-genre", action="store_true")
    parser.add_argument("--errors", action="store_true", help="include incorrect examples in JSON")
    args = parser.parse_args()
    if args.compare:
        if args.gold or args.by_genre:
            parser.error("--compare uses a fixed collection of three datasets")
        from hayate import Analyzer
        with Analyzer() as analyzer:
            result = compare(analyzer.analyze, args.errors)
        print(json.dumps(result, ensure_ascii=False, indent=2))
        return
    args.gold = args.gold or ROOT / "tests/gold.tsv"
    corpus = list(dataset(args.gold))
    with ExitStack() as stack:
        if args.mecab:
            analyze, reference_info = reference()
        else:
            from hayate import Analyzer
            analyze = stack.enter_context(Analyzer()).analyze
        total, groups, errors = Counter(), defaultdict(Counter), []
        for genre, text, gold in corpus:
            pred = index_tokens(text, analyze(text))
            cnt = score(text, gold, pred)
            total.update(cnt)
            groups[genre].update(cnt)
            if args.errors and not cnt["exact_documents"]:
                errors.append(dict(text=text, gold=list(gold.values()), predicted=list(pred.values())))
        probe = [r["surface"] for r in index_tokens(PROBE, analyze(PROBE)).values()]
    result = dict(engine="mecab" if args.mecab else "hayate", dataset=args.gold.name,
                  unscored_probe=probe, **metrics(total))
    if args.mecab:
        result["reference"] = reference_info
    if args.by_genre:
        result["by_genre"] = {k: metrics(v) for k, v in groups.items()}
    if args.errors:
        result["errors"] = errors
    print(json.dumps(result, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
