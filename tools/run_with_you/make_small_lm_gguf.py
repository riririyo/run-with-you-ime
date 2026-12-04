#!/usr/bin/env python3
"""Make the small next-word model (llm-jp-3-150m, Apache-2.0) as a Q4_K_M GGUF.

Not part of the IME build; a recipe used to measure tier (b) (see SAKIYOMI.md).
llm-jp-3 ships only a Hugging Face `tokenizer.json` (Unigram) and llama.cpp's
converter cannot read that, so a sentencepiece `tokenizer.model` is written
from the same pieces and scores first.

Usage (needs torch-free tools only: huggingface_hub, sentencepiece, protobuf;
a built llama.cpp for llama-quantize):
  python3 make_small_lm_gguf.py WORKDIR /path/to/llama.cpp /path/to/llama-quantize
WORKDIR must be a new empty directory.
"""
import json
import os
import subprocess
import sys

REPO = "llm-jp/llm-jp-3-150m"


def main():
    work, llama_cpp, quantize = sys.argv[1:4]
    if os.listdir(work):
        sys.exit("WORKDIR must be empty")
    from huggingface_hub import snapshot_download
    from sentencepiece import sentencepiece_model_pb2 as pb

    snap = snapshot_download(REPO, local_dir=os.path.join(work, "hf"),
                             allow_patterns=["*.json", "*.safetensors", "README*"])
    tok = json.load(open(os.path.join(snap, "tokenizer.json")))
    special = {a["id"] for a in tok["added_tokens"]}
    m = pb.ModelProto()
    m.trainer_spec.model_type = pb.TrainerSpec.UNIGRAM
    m.trainer_spec.vocab_size = len(tok["model"]["vocab"])
    m.trainer_spec.byte_fallback = True
    m.trainer_spec.unk_id, m.trainer_spec.bos_id = 0, 1
    m.trainer_spec.eos_id, m.trainer_spec.pad_id = 2, -1
    m.normalizer_spec.name = "identity"
    m.normalizer_spec.add_dummy_prefix = True
    m.normalizer_spec.remove_extra_whitespaces = False
    m.normalizer_spec.escape_whitespaces = True
    types = pb.ModelProto.SentencePiece
    for i, (piece, score) in enumerate(tok["model"]["vocab"]):
        sp = m.pieces.add()
        sp.piece, sp.score = piece, score
        if i == 0:
            sp.type = types.UNKNOWN
        elif i in special:
            sp.type = types.CONTROL
        elif piece.startswith("<0x") and len(piece) == 6:
            sp.type = types.BYTE
        else:
            sp.type = types.NORMAL
    open(os.path.join(snap, "tokenizer.model"), "wb").write(m.SerializeToString())
    f16 = os.path.join(work, "f16.gguf")
    subprocess.check_call([sys.executable, os.path.join(llama_cpp, "convert_hf_to_gguf.py"),
                           snap, "--outfile", f16, "--outtype", "f16"])
    out = os.path.join(work, "llm-jp-3-150m-Q4_K_M.gguf")
    subprocess.check_call([quantize, f16, out, "Q4_K_M"])
    print(out)


if __name__ == "__main__":
    main()
