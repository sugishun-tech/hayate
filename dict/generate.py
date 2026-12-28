#!/usr/bin/env python3
"""Expand the small, original Hayate vocabulary to seven-column UTF-8 TSV."""
from pathlib import Path
import sys

SOURCE = Path(__file__).resolve().parent
KANA = str.maketrans({i: i + 0x60 for i in range(0x3041, 0x3097)})


def entries(filename, section=None):
    for n, line in enumerate((SOURCE / filename).read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        if line.startswith("[") and line.endswith("]"):
            section = line[1:-1]
            continue
        for token in line.split():
            fields = token.split("|")
            if len(fields) > 3 or not section or not fields[0]:
                raise ValueError(f"{filename}:{n} invalid entry {token}")
            surface, yomi, cost = fields + [""] * (3 - len(fields))
            yomi = (yomi or surface).translate(KANA)
            if not all("ァ" <= ch <= "ヺ" or ch == "ー" for ch in yomi):
                raise ValueError(f"{filename}:{n} missing or invalid reading for {surface}")
            yield section, surface, yomi, int(cost) if cost else None


# Suffixes for each stem. The final one precedes て/た or で/だ.
GODAN = {
    "う": "わいえおっ", "く": "かきけこい", "ぐ": "がぎげごい",
    "す": "さしせそし", "つ": "たちてとっ", "ぬ": "なにねのん",
    "ぶ": "ばびべぼん", "む": "まみめもん", "る": "らりれろっ",
}


def inflections(section, base):
    """Yield surface suffix, reading suffix, form and relative lexical cost."""
    if section == "五段":
        a, i, e, o, te = GODAN[base[-1]]
        if base in {"行く", "いく", "ゆく"}:
            te = "っ"
        yield a, a, "未然形", 80
        yield i, i, "連用形", 0
        if i != te:
            yield te, te, "連用タ接続", 0
        yield e, e, "仮定形", 60
        yield e, e, "命令ｅ", 80
        yield o, o, "未然ウ接続", 120
    elif section == "一段":
        yield "", "", "連用形", 0
        yield "", "", "未然形", 40
        yield "れ", "れ", "仮定形", 60
        if base != "くれる":
            yield "ろ", "ろ", "命令ｒｏ", 80
            yield "よ", "よ", "命令ｙｏ", 110
    elif section == "形容詞":
        if base == "いい":
            return  # Irregular non-final forms are shared with よい.
        yield "かっ", "かっ", "連用タ接続", 0
        yield "く", "く", "連用テ接続", 0
        yield "けれ", "けれ", "仮定形", 60
        yield "かろ", "かろ", "未然ウ接続", 120
    else:
        raise ValueError(section)


def generate():
    for filename, default in (("nouns.txt", "名詞"), ("function.txt", None)):
        for pos, word, yomi, cost in entries(filename, default):
            if cost is None:
                cost = {"名詞": 1000, "助詞": 600, "接頭詞": 600}.get(pos, 850)
            yield word, word, pos, yomi, "*", "*", cost

    for section, base, yomi, cost in entries("verbs.txt"):
        if len(base) < 2 or len(yomi) < 2 or not yomi.endswith(base[-1].translate(KANA)):
            raise ValueError(f"invalid stem {base}, {yomi}")
        if cost is None:
            cost = 900
        pos = "形容詞" if section == "形容詞" else "動詞"
        ctype = section
        if section == "五段":
            row = "ワ" if base[-1] == "う" else GODAN[base[-1]][0].translate(KANA)
            ctype = f"五段・{row}行"
            if base in {"行く", "いく", "ゆく"}:
                ctype += "促音便"
            elif base in {"くださる", "下さる", "ござる", "いらっしゃる", "おっしゃる", "なさる"}:
                ctype += "特殊"
        elif not base.endswith("い" if section == "形容詞" else "る"):
            raise ValueError(f"wrong inflection class for {base}")
        yield base, base, pos, yomi, ctype, "基本形", cost
        for suffix, reading, form, delta in inflections(section, base):
            yield (base[:-1] + suffix, base, pos, yomi[:-1] + reading.translate(KANA),
                   ctype, form, cost + delta)

    # Short and irregular paradigms are easier to audit as explicit rows.
    for line in (SOURCE / "irregular.txt").read_text(encoding="utf-8").splitlines():
        if line.strip() and not line.startswith("#"):
            surface, base, pos, reading, ctype, form, cost = line.split()
            yield surface, base, pos, reading.translate(KANA), ctype, form, int(cost)

    for ch in "。、，．！？!?.,:;：；・「」『』（）()【】［］[]〈〉《》…―〜～♪％%＋+＝=/／&＆@＠☆★※￥":
        yield ch, ch, "記号", ch, "*", "*", 200


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    seen = set()
    for row in generate():
        if row[2] != "記号" and not all("ァ" <= c <= "ヺ" or c == "ー" for c in row[3]):
            raise ValueError(f"invalid reading {row}")
        if row[:-1] in seen:
            raise ValueError(f"duplicate {row}")
        seen.add(row[:-1])
        print(*row, sep="\t")
