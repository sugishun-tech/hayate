"""Reference leftmost-longest matching for fully covered user-dictionary text."""


def solve(text, entries):
    # Prefer the first input row when length and cost are equal.
    words = sorted(entries, key=lambda item: (-len(item[0]), item[2]))
    result = []
    i = 0
    while i < len(text):
        word, lemma, _ = next(row for row in words if text.startswith(row[0], i))
        result.append((word, lemma))
        i += len(word)
    return result
