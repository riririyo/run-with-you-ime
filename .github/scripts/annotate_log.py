#!/usr/bin/env python3
"""Run with you CI helper: copy build / test errors into run annotations.

The run logs of a public repository can only be downloaded with a token, but
annotations can be read by anyone. This prints the interesting lines of a
Bazel log as a few `::error::` annotations.
"""
import re
import sys

PATTERN = re.compile(
    r"(error[: ]|ERROR|FAILED|Failure|FAILURE|Expected|Which is|Value of|"
    r"Actual|undefined reference|unresolved external|fatal|No such file|"
    r"in passing argument|candidate|Check failed|SIG[A-Z]{3,}|terminate called|"
    r"Aborted|\*\*\* |\[ RUN|Segmentation)"
)
NOISE = re.compile(r"deprecated|declared here|^\s*\|\s*\^?~*\s*$")
CHUNK = 3500
MAX_ANNOTATIONS = 9


def main() -> int:
    path = sys.argv[1]
    with open(path, "rb") as f:
        lines = f.read().decode("utf-8", errors="replace").splitlines()
    keep = []
    seen = set()
    for i, line in enumerate(lines):
        if PATTERN.search(line) and not NOISE.search(line):
            for j in range(max(0, i - 1), min(len(lines), i + 6)):
                if j not in seen and not NOISE.search(lines[j]):
                    seen.add(j)
                    keep.append(lines[j].rstrip()[:400])
    if not keep:
        keep = [l.rstrip()[:400] for l in lines[-60:]]
    text = "\n".join(keep)
    chunks = [text[i:i + CHUNK] for i in range(0, len(text), CHUNK)]
    for n, chunk in enumerate(chunks[:MAX_ANNOTATIONS]):
        body = (chunk.replace("%", "%25").replace("\r", "%0D")
                .replace("\n", "%0A"))
        print(f"::error title=bazel log part {n + 1}::{body}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
