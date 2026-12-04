# Training text for the continuation tables

Everything in this directory was written for this project (BSD-3-Clause, like
the repository). No text was copied from a book, a web page, a chat log, a
corpus or a language model's training data set, and none of it is personal
data (the people are generic: 田中さん, 山田部長, ...).

Format: one sentence per line; a blank line ends a "document" (a short text
about one subject: the words in one document are taken as related).
Lines starting with `#` are comments.

`gen_continuation_data.py` reads every `*.txt` here. The evaluation sentences
(`src/evaluation/sakiyomi/data/eval_conversations.txt`, `conv_cases.txt`) must
not be in this directory; `check_corpus_overlap.py` fails when a sentence or a
long part of one is shared.
