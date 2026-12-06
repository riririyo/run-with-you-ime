# Continuation tables (Run with you)

General-purpose data for the "next word" candidates. **No Wikipedia / dolly
(CC BY-SA) data is used any more.** Sources:

- `corpus/*.txt`: about 1,050 sentences written for this project (BSD-3-Clause,
  like the repository), see `corpus/README.md`.
- Tatoeba, Japanese sentences (CC BY 2.0 FR, attribution in
  `THIRD_PARTY_NOTICES.md`), filtered by `tools/run_with_you/fetch_tatoeba_sentences.py`
  (no first names, no violent / sexual / insulting words, at most 60 characters).
  The sentence list is not stored here, only the tables built from it.

Rebuild (from the repository root):

```
python3 -I tools/run_with_you/fetch_tatoeba_sentences.py /tmp/tatoeba.txt
python3 -I tools/run_with_you/check_corpus_overlap.py --extra /tmp/tatoeba.txt --clean-extra /tmp/tatoeba_nolap.txt
python3 -I src/data/continuation/gen_continuation_data.py --extra /tmp/tatoeba_nolap.txt \
  --extra-weight 1 --p-max_df 0.01 --p-min_lift 3 --p-lo 5 --p-hi 35 src/data/continuation
```

`check_corpus_overlap.py` fails (and `--clean-extra` removes lines) when a training
sentence is, or shares 14 characters with, a sentence of the evaluation sets
(`src/evaluation/sakiyomi/data/eval_conversations.txt`, `conv_cases.txt`): no leakage.

These files hold no user history and no personal data. Do not add any.

- `continuation_assoc.inc` word -> words that appear in the same text
- `continuation_flow.inc`  word -> the next content word after it (particles skipped)

Both are lists of "word" = a run of kanji / katakana / latin letters, the same
units `prediction/topic_memory.cc` extracts. Scores are kept low on purpose (the
list stays empty unless several signals agree).

Tone tables (hand written, no user data, same license as the project):

- `topic_clusters.inc` word -> fine / coarse topic cluster id of the 100,000
  most common kanji and katakana words (about 2 MB). Built by
  `gen_topic_clusters.py` from chiVe v1.3 mc90 (Apache License 2.0, NINJAL and
  Works Applications; https://github.com/WorksApplications/chiVe), k-means over
  its vectors. Only cluster ids are kept, not the vectors.
- `app_tone_apps.inc`   application executable name -> tone
- `app_tone_titles.inc` browser window title keyword -> tone
- `tone_words.inc`      tone -> endings / closing phrases that get a bonus
