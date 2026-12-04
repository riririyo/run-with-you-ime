// Copyright 2026 Run with you contributors (BSD-3-Clause, same terms as Mozc).
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//     * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include "rewriter/sentence_rewrite.h"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <mutex>  // NOLINT
#include <string>
#include <utility>
#include <vector>

namespace mozc::rewrite {
namespace {

using U = std::u32string;

// ---------------------------------------------------------------- UTF-8
U Decode(const std::string& s) {
  U out;
  size_t i = 0;
  while (i < s.size()) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    char32_t cp = 0;
    int n = 1;
    if (c < 0x80) {
      cp = c;
    } else if ((c >> 5) == 0x6) {
      cp = c & 0x1f;
      n = 2;
    } else if ((c >> 4) == 0xe) {
      cp = c & 0x0f;
      n = 3;
    } else if ((c >> 3) == 0x1e) {
      cp = c & 0x07;
      n = 4;
    } else {
      ++i;
      continue;
    }
    if (i + n > s.size()) break;
    for (int k = 1; k < n; ++k) {
      cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3f);
    }
    out.push_back(cp);
    i += n;
  }
  return out;
}

std::string Encode(const U& u) {
  std::string out;
  for (char32_t cp : u) {
    if (cp < 0x80) {
      out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
      out.push_back(static_cast<char>(0xc0 | (cp >> 6)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    } else if (cp < 0x10000) {
      out.push_back(static_cast<char>(0xe0 | (cp >> 12)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    } else {
      out.push_back(static_cast<char>(0xf0 | (cp >> 18)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3f)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    }
  }
  return out;
}

// ------------------------------------------------------------ characters
bool In(char32_t c, const char32_t* set) {
  for (; *set != 0; ++set) {
    if (*set == c) return true;
  }
  return false;
}
bool IsKanji(char32_t c) {
  return (c >= 0x4E00 && c <= 0x9FFF) || c == 0x3005 ||
         (c >= 0x3400 && c <= 0x4DBF);
}
// Hiragana rows (voiced and half-voiced kana are put with their row).
constexpr char32_t kRowA[] = U"あかがさざただなはばぱまやらわ";
constexpr char32_t kRowI[] = U"いきぎしじちぢにひびぴみり";
constexpr char32_t kRowU[] = U"うくぐすずつづぬふぶぷむゆる";
constexpr char32_t kRowE[] = U"えけげせぜてでねへべぺめれ";
constexpr char32_t kRowO[] = U"おこごそぞとどのほぼぽもよろを";

bool EndsWith(const U& s, const U& suffix) {
  return s.size() >= suffix.size() &&
         s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}
bool StartsWith(const U& s, const U& prefix) {
  return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}
bool Contains(const U& s, const U& part) {
  return s.find(part) != U::npos;
}
U Chop(const U& s, size_t n) { return s.substr(0, s.size() - n); }

// Row conversions for godan stems. i-row -> others.
char32_t IToU(char32_t c) {
  switch (c) {
    case U'き': return U'く';
    case U'ぎ': return U'ぐ';
    case U'し': return U'す';
    case U'ち': return U'つ';
    case U'に': return U'ぬ';
    case U'び': return U'ぶ';
    case U'み': return U'む';
    case U'り': return U'る';
    case U'い': return U'う';
  }
  return 0;
}
char32_t UToI(char32_t c) {
  switch (c) {
    case U'く': return U'き';
    case U'ぐ': return U'ぎ';
    case U'す': return U'し';
    case U'つ': return U'ち';
    case U'ぬ': return U'に';
    case U'ぶ': return U'び';
    case U'む': return U'み';
    case U'る': return U'り';
    case U'う': return U'い';
  }
  return 0;
}
char32_t IToA(char32_t c) {
  switch (c) {
    case U'き': return U'か';
    case U'ぎ': return U'が';
    case U'し': return U'さ';
    case U'ち': return U'た';
    case U'に': return U'な';
    case U'び': return U'ば';
    case U'み': return U'ま';
    case U'り': return U'ら';
    case U'い': return U'わ';
  }
  return 0;
}
char32_t IToO(char32_t c) {
  switch (c) {
    case U'き': return U'こ';
    case U'ぎ': return U'ご';
    case U'し': return U'そ';
    case U'ち': return U'と';
    case U'に': return U'の';
    case U'び': return U'ぼ';
    case U'み': return U'も';
    case U'り': return U'ろ';
    case U'い': return U'お';
  }
  return 0;
}
// Plain past ending of a godan verb whose polite stem ends with `c`.
const char32_t* IToPast(char32_t c) {
  switch (c) {
    case U'き': return U"いた";
    case U'ぎ': return U"いだ";
    case U'し': return U"した";
    case U'ち':
    case U'り':
    case U'い': return U"った";
    case U'に':
    case U'び':
    case U'み': return U"んだ";
  }
  return nullptr;
}

// ----------------------------------------------------------------- verbs
enum class VC { kUnknown, kIchidan, kGodan, kSuru, kKuru };
struct Stem {
  U text;  // polite stem: 食べ / 行き / 確認し / 来 / き
  VC vc = VC::kUnknown;
};

bool IsIchidanIStem(const U& stem) {
  static const U kList[] = {U"起き", U"でき", U"生き", U"落ち",
                            U"借り", U"降り", U"足り", U"浴び", U"過ぎ",
                            U"用い", U"飽き", U"伸び", U"延び", U"満ち",
                            U"尽き", U"帯び", U"報い", U"悔い", U"老い",
                            U"あび", U"すぎ", U"おち"};
  // Kana-only stems such as おき / かり / たり are ambiguous (置き, 分かり)
  // and are treated as godan.
  for (const U& w : kList) {
    if (EndsWith(stem, w)) return true;
  }
  return false;
}

// `stem` is the polite stem (the part before ます).
Stem ClassifyStem(const U& stem) {
  Stem out;
  out.text = stem;
  if (stem.empty()) return out;
  const char32_t last = stem.back();
  if (last == U'来') {
    out.vc = VC::kKuru;
    return out;
  }
  if (stem == U"き" || EndsWith(stem, U"てき")) {
    out.vc = VC::kKuru;
    return out;
  }
  if (EndsWith(stem, U"てい") || EndsWith(stem, U"でい") || stem == U"い") {
    out.vc = VC::kIchidan;
    return out;
  }
  if (In(last, kRowE)) {
    out.vc = VC::kIchidan;
    return out;
  }
  if (last == U'し') {
    const size_t n = stem.size();
    if (n == 1) {
      out.vc = VC::kSuru;
    } else {
      const char32_t prev = stem[n - 2];
      if (IsKanji(prev) && n >= 3 && IsKanji(stem[n - 3])) {
        out.vc = VC::kSuru;
      } else if (In(prev, U"いとしに")) {
        out.vc = VC::kSuru;
      } else {
        out.vc = VC::kGodan;
      }
    }
    return out;
  }
  if (In(last, kRowI)) {
    if (last == U'じ' || IsIchidanIStem(stem)) {
      out.vc = VC::kIchidan;
    } else {
      out.vc = VC::kGodan;
    }
    return out;
  }
  if (IsKanji(last)) {
    if (In(last, U"見寝着出居得似煮経射鋳干")) out.vc = VC::kIchidan;
    return out;
  }
  return out;
}

// Dictionary form -> polite stem. kUnknown when not understood.
Stem StemFromDict(const U& w) {
  Stem out;
  if (w.size() < 2) return out;
  const char32_t last = w.back();
  const char32_t prev = w[w.size() - 2];
  if (EndsWith(w, U"する")) {
    out.text = Chop(w, 2) + U"し";
    out.vc = VC::kSuru;
    return out;
  }
  if (EndsWith(w, U"来る")) {
    out.text = Chop(w, 1);
    out.vc = VC::kKuru;
    return out;
  }
  if (w == U"くる" || EndsWith(w, U"てくる") || EndsWith(w, U"でくる")) {
    out.text = Chop(w, 2) + U"き";
    out.vc = VC::kKuru;
    return out;
  }
  if (!In(last, kRowU)) return out;
  if (last == U'る') {
    if (w == U"いる" || EndsWith(w, U"ている") || EndsWith(w, U"でいる") ||
        EndsWith(w, U"にいる") || EndsWith(w, U"がいる") ||
        EndsWith(w, U"もいる")) {
      out.text = Chop(w, 1);
      out.vc = VC::kIchidan;
      return out;
    }
    static const U kUnsure[] = {U"かえる", U"きる", U"ける", U"へる", U"しゃべる",
                                U"すべる", U"ちる", U"にぎる", U"ひねる"};
    for (const U& e : kUnsure) {
      if (EndsWith(w, e)) {
        if (e == U"ける") break;  // 受ける・開ける: all ichidan
        return out;
      }
    }
    if (In(prev, kRowE)) {
      out.text = Chop(w, 1);
      out.vc = VC::kIchidan;
      return out;
    }
    if (In(prev, kRowI)) {
      static const U kIchi[] = {U"おきる", U"できる", U"いきる", U"おりる",
                                U"かりる", U"たりる", U"あびる", U"すぎる",
                                U"おちる", U"みる",   U"にる"};
      bool ichi = prev == U'じ';
      for (const U& e : kIchi) {
        if (EndsWith(w, e)) ichi = true;
      }
      if (ichi) {
        out.text = Chop(w, 1);
        out.vc = VC::kIchidan;
        return out;
      }
      if (prev == U'き' || prev == U'み') {
        // きる / みる alone are ambiguous (着る・切る).
        if (w.size() == 2) return out;
      }
      out.text = Chop(w, 1) + U"り";
      out.vc = VC::kGodan;
      return out;
    }
    if (IsKanji(prev)) {
      if (In(prev, U"見寝着出居得似煮経射鋳干")) {
        out.text = Chop(w, 1);
        out.vc = VC::kIchidan;
        return out;
      }
      out.text = Chop(w, 1) + U"り";
      out.vc = VC::kGodan;
      return out;
    }
    if (In(prev, kRowA) || In(prev, kRowU) || In(prev, kRowO) ||
        prev == U'ー' || (prev >= 0x30A0 && prev <= 0x30FF)) {
      out.text = Chop(w, 1) + U"り";
      out.vc = VC::kGodan;
      return out;
    }
    return out;
  }
  // Other u-row endings: く ぐ す つ ぬ ぶ む う.
  if (last == U'う') {
    if (!(IsKanji(prev) || In(prev, kRowA) || prev == U'い')) return out;
  } else if (!(IsKanji(prev) || In(prev, kRowA) || In(prev, kRowI) ||
               In(prev, kRowU) || In(prev, kRowE) || In(prev, kRowO))) {
    return out;
  }
  if (w == U"いう" || EndsWith(w, U"いう")) {
    // 言う written in kana; fine.
  }
  out.text = Chop(w, 1);
  out.text.push_back(UToI(last));
  out.vc = VC::kGodan;
  return out;
}

enum class Form { kNonPast, kPast, kNegative, kNegPast, kVolitional };

// Plain form from a polite stem.
bool PlainForm(const Stem& s, Form form, U* out) {
  const U& t = s.text;
  switch (s.vc) {
    case VC::kIchidan:
      switch (form) {
        case Form::kNonPast: *out = t + U"る"; return true;
        case Form::kPast: *out = t + U"た"; return true;
        case Form::kNegative: *out = t + U"ない"; return true;
        case Form::kNegPast: *out = t + U"なかった"; return true;
        case Form::kVolitional: *out = t + U"よう"; return true;
      }
      return false;
    case VC::kGodan: {
      const char32_t l = t.back();
      const U head = Chop(t, 1);
      switch (form) {
        case Form::kNonPast: *out = head + IToU(l); return true;
        case Form::kPast: {
          const char32_t* past = IToPast(l);
          if (past == nullptr) return false;
          if (l == U'き' && EndsWith(t, U"行き")) {
            *out = head + U"った";
          } else {
            *out = head + past;
          }
          return true;
        }
        case Form::kNegative:
        case Form::kNegPast: {
          const char32_t a = IToA(l);
          if (a == 0) return false;
          *out = head + a + (form == Form::kNegative ? U"ない" : U"なかった");
          return true;
        }
        case Form::kVolitional: {
          const char32_t o = IToO(l);
          if (o == 0) return false;
          *out = head + o + U"う";
          return true;
        }
      }
      return false;
    }
    case VC::kSuru: {
      const U head = Chop(t, 1);
      switch (form) {
        case Form::kNonPast: *out = head + U"する"; return true;
        case Form::kPast: *out = head + U"した"; return true;
        case Form::kNegative: *out = head + U"しない"; return true;
        case Form::kNegPast: *out = head + U"しなかった"; return true;
        case Form::kVolitional: *out = head + U"しよう"; return true;
      }
      return false;
    }
    case VC::kKuru: {
      const bool kanji = t.back() == U'来';
      const U head = Chop(t, 1);
      const U k = kanji ? U"来" : U"";
      switch (form) {
        case Form::kNonPast: *out = head + (kanji ? U"来る" : U"くる"); return true;
        case Form::kPast: *out = head + (kanji ? U"来た" : U"きた"); return true;
        case Form::kNegative: *out = head + (kanji ? U"来ない" : U"こない"); return true;
        case Form::kNegPast: *out = head + (kanji ? U"来なかった" : U"こなかった"); return true;
        case Form::kVolitional: *out = head + (kanji ? U"来よう" : U"こよう"); return true;
      }
      (void)k;
      return false;
    }
    default:
      return false;
  }
}

// Polite form from a polite stem.
U PoliteForm(const Stem& s, Form form) {
  switch (form) {
    case Form::kNonPast: return s.text + U"ます";
    case Form::kPast: return s.text + U"ました";
    case Form::kNegative: return s.text + U"ません";
    case Form::kNegPast: return s.text + U"ませんでした";
    case Form::kVolitional: return s.text + U"ましょう";
  }
  return s.text;
}

// Past tense verbs the generic rule cannot see (the stem is known by the
// word before た/だ): plain suffix -> polite suffix.
const std::pair<U, U> kPastTable[] = {
    // ～った (買う, 持つ, 帰る ...)
    {U"買った", U"買いました"}, {U"言った", U"言いました"},
    {U"思った", U"思いました"}, {U"使った", U"使いました"},
    {U"会った", U"会いました"}, {U"笑った", U"笑いました"},
    {U"習った", U"習いました"}, {U"違った", U"違いました"},
    {U"洗った", U"洗いました"}, {U"払った", U"払いました"},
    {U"戦った", U"戦いました"}, {U"手伝った", U"手伝いました"},
    {U"拾った", U"拾いました"}, {U"誘った", U"誘いました"},
    {U"もらった", U"もらいました"}, {U"つかった", U"つかいました"},
    {U"おもった", U"おもいました"},
    {U"帰った", U"帰りました"}, {U"入った", U"入りました"},
    {U"走った", U"走りました"}, {U"作った", U"作りました"},
    {U"取った", U"取りました"}, {U"乗った", U"乗りました"},
    {U"売った", U"売りました"}, {U"座った", U"座りました"},
    {U"知った", U"知りました"}, {U"切った", U"切りました"},
    {U"降った", U"降りました"}, {U"撮った", U"撮りました"},
    {U"送った", U"送りました"}, {U"変わった", U"変わりました"},
    {U"助かった", U"助かりました"}, {U"預かった", U"預かりました"},
    {U"授かった", U"授かりました"}, {U"儲かった", U"儲かりました"},
    {U"終わった", U"終わりました"}, {U"始まった", U"始まりました"},
    {U"決まった", U"決まりました"}, {U"集まった", U"集まりました"},
    {U"分かった", U"分かりました"}, {U"わかった", U"わかりました"},
    {U"頑張った", U"頑張りました"}, {U"困った", U"困りました"},
    {U"なった", U"なりました"}, {U"あった", U"ありました"},
    {U"やった", U"やりました"}, {U"つくった", U"つくりました"},
    {U"かえった", U"かえりました"}, {U"はいった", U"はいりました"},
    {U"おわった", U"おわりました"}, {U"渡った", U"渡りました"},
    {U"持った", U"持ちました"}, {U"待った", U"待ちました"},
    {U"立った", U"立ちました"}, {U"勝った", U"勝ちました"},
    {U"打った", U"打ちました"}, {U"育った", U"育ちました"},
    {U"経った", U"経ちました"}, {U"行った", U"行きました"},
    // ～んだ
    {U"読んだ", U"読みました"}, {U"飲んだ", U"飲みました"},
    {U"休んだ", U"休みました"}, {U"楽しんだ", U"楽しみました"},
    {U"住んだ", U"住みました"}, {U"頼んだ", U"頼みました"},
    {U"選んだ", U"選びました"}, {U"遊んだ", U"遊びました"},
    {U"呼んだ", U"呼びました"}, {U"学んだ", U"学びました"},
    {U"進んだ", U"進みました"}, {U"運んだ", U"運びました"},
    {U"並んだ", U"並びました"}, {U"悩んだ", U"悩みました"},
    {U"死んだ", U"死にました"}, {U"包んだ", U"包みました"},
    // ～いた / ～いだ
    {U"書いた", U"書きました"}, {U"聞いた", U"聞きました"},
    {U"歩いた", U"歩きました"}, {U"置いた", U"置きました"},
    {U"働いた", U"働きました"}, {U"動いた", U"動きました"},
    {U"着いた", U"着きました"}, {U"続いた", U"続きました"},
    {U"開いた", U"開きました"}, {U"引いた", U"引きました"},
    {U"焼いた", U"焼きました"}, {U"泣いた", U"泣きました"},
    {U"泳いだ", U"泳ぎました"}, {U"急いだ", U"急ぎました"},
    {U"脱いだ", U"脱ぎました"},
};

// Fixed endings, plain -> polite (longest suffix wins; checked first).
const std::pair<U, U> kPoliteFixed[] = {
    {U"ありがとう", U"ありがとうございます"},
    {U"ありがと", U"ありがとうございます"},
    {U"おはよう", U"おはようございます"},
    {U"おめでとう", U"おめでとうございます"},
    {U"ごめん", U"ごめんなさい"},
    {U"ごめんね", U"ごめんなさい"},
    {U"お疲れ", U"お疲れ様です"},
    {U"おつかれ", U"お疲れ様です"},
    {U"お疲れ様", U"お疲れ様です"},
    {U"よろしく", U"よろしくお願いします"},
    {U"お願い", U"お願いします"},
    {U"了解", U"了解しました"},
    {U"りょうかい", U"了解しました"},
    {U"わかった", U"分かりました"},
    {U"分かった", U"分かりました"},
    {U"いいよ", U"いいですよ"},
    {U"そうだね", U"そうですね"},
    {U"そうだよ", U"そうですよ"},
    {U"そうだよね", U"そうですよね"},
    {U"だめ", U"だめです"},
    {U"ダメ", U"ダメです"},
    {U"大丈夫", U"大丈夫です"},
    {U"はい", U"はい"},
    {U"ちがう", U"違います"},
    {U"違う", U"違います"},
    {U"ない", U"ありません"},
    {U"ある", U"あります"},
    {U"いる", U"います"},
    {U"いない", U"いません"},
    {U"じゃない", U"ではありません"},
    {U"ではない", U"ではありません"},
    {U"じゃなかった", U"ではありませんでした"},
    {U"ではなかった", U"ではありませんでした"},
    {U"なかった", U"ありませんでした"},
    {U"だった", U"でした"},
    {U"だろう", U"でしょう"},
    {U"であった", U"でした"},
    {U"である", U"です"},
    {U"かもしれない", U"かもしれません"},
    {U"に違いない", U"に違いありません"},
    {U"ていない", U"ていません"},
    {U"ている", U"ています"},
    {U"ていた", U"ていました"},
    {U"たかった", U"たかったです"},
    {U"たい", U"たいです"},
    {U"くない", U"くないです"},
    {U"くなかった", U"くなかったです"},
    {U"しかった", U"しかったです"},
    {U"よかった", U"よかったです"},
    {U"すごかった", U"すごかったです"},
    {U"しよう", U"しましょう"},
    {U"した", U"しました"},
    {U"しない", U"しません"},
    {U"しなかった", U"しませんでした"},
    {U"できない", U"できません"},
    {U"わからない", U"わかりません"},
    {U"分からない", U"分かりません"},
    {U"知らない", U"知りません"},
    {U"行かない", U"行きません"},
    {U"来ない", U"来ません"},
    {U"いけない", U"いけません"},
    {U"ならない", U"なりません"},
    {U"すごい", U"すごいです"},
    {U"いい", U"いいです"},
    {U"よい", U"よいです"},
    {U"多い", U"多いです"},
    {U"少ない", U"少ないです"},
    {U"危ない", U"危ないです"},
    {U"おいしい", U"おいしいです"},
    {U"つまらない", U"つまらないです"},
    {U"くだらない", U"くだらないです"},
    {U"もったいない", U"もったいないです"},
    {U"仕方ない", U"仕方ありません"},
    {U"しょうがない", U"しょうがありません"},
    {U"申し訳ない", U"申し訳ありません"},
    {U"申し訳なかった", U"申し訳ありませんでした"},
};

bool EndsWithAny(const U& s, std::initializer_list<const char32_t*> list) {
  for (const char32_t* e : list) {
    if (EndsWith(s, U(e))) return true;
  }
  return false;
}

bool LooksPolite(const U& b) {
  return EndsWithAny(b, {U"です", U"ます", U"でした", U"ました", U"ません",
                         U"ください", U"ございます", U"でしょう", U"ましょう",
                         U"ませんか", U"ますか", U"ですか", U"ませんでした",
                         U"ございました", U"いたします", U"お願いします",
                         U"でしょうか", U"くださいませ"});
}

// Plain -> polite for the final clause. false = the rules do not know.
bool PoliteRest(const U& rest, U* out) {
  if (rest.empty()) return false;
  if (LooksPolite(rest)) {
    *out = rest;
    return true;
  }
  // Fixed endings, longest first. Short words that are only a whole sentence
  // (ない, ある, ...) must be the whole text.
  size_t best = 0;
  const std::pair<U, U>* hit = nullptr;
  for (const auto& e : kPoliteFixed) {
    if (!EndsWith(rest, e.first) || e.first.size() <= best) continue;
    if (rest.size() > e.first.size() &&
        (e.first == U"ない" || e.first == U"ある" || e.first == U"いる" ||
         e.first == U"いない" || e.first == U"なかった" || e.first == U"はい" ||
         e.first == U"だめ" || e.first == U"ダメ" || e.first == U"大丈夫" ||
         e.first == U"お願い" || e.first == U"了解" || e.first == U"違う" ||
         e.first == U"ちがう")) {
      continue;
    }
    best = e.first.size();
    hit = &e;
  }
  if (hit != nullptr) {
    *out = Chop(rest, hit->first.size()) + hit->second;
    return true;
  }
  // Past tense verbs by table.
  for (const auto& e : kPastTable) {
    if (EndsWith(rest, e.first)) {
      *out = Chop(rest, e.first.size()) + e.second;
      return true;
    }
  }
  // 名詞/形容動詞 + だ.
  if (EndsWith(rest, U"んだ")) {
    if (EndsWith(rest, U"なんだ")) {
      *out = Chop(rest, 1) + U"です";
      return true;
    }
    return false;  // 読んだ ... not in the table
  }
  if ((EndsWith(rest, U"いだ") || EndsWith(rest, U"いた") ||
       EndsWith(rest, U"った")) &&
      !EndsWith(rest, U"なかった")) {
    return false;
  }
  if (rest.back() == U'だ' && rest.size() >= 2) {
    *out = Chop(rest, 1) + U"です";
    return true;
  }
  // た after an e-row kana: 食べた, 決めた, 受けた ...
  if (rest.back() == U'た' && rest.size() >= 2 &&
      In(rest[rest.size() - 2], kRowE)) {
    *out = Chop(rest, 1) + U"ました";
    return true;
  }
  // ない / なかった after a godan a-row kana or an ichidan stem.
  const bool nakatta = EndsWith(rest, U"なかった");
  if ((EndsWith(rest, U"ない") || nakatta) && rest.size() >= 3) {
    const size_t suf = nakatta ? 4 : 2;
    const U polite_suf = nakatta ? U"ませんでした" : U"ません";
    if (rest.size() < suf + 1) return false;
    const char32_t before = rest[rest.size() - suf - 1];
    const bool has_prev = rest.size() >= suf + 2;
    const char32_t prev2 = has_prev ? rest[rest.size() - suf - 2] : 0;
    if (In(before, kRowE) &&
        (!has_prev || IsKanji(prev2) || In(prev2, kRowA) || In(prev2, kRowE) ||
         In(prev2, kRowI))) {
      *out = Chop(rest, suf) + polite_suf;  // 食べない -> 食べません
      return true;
    }
    if (In(before, kRowA) && has_prev && IsKanji(prev2)) {
      // 行かない -> 行きません (kanji stem + a-row kana)
      char32_t i_row = 0;
      switch (before) {
        case U'か': i_row = U'き'; break;
        case U'が': i_row = U'ぎ'; break;
        case U'さ': i_row = U'し'; break;
        case U'た': i_row = U'ち'; break;
        case U'な': i_row = U'に'; break;
        case U'ば': i_row = U'び'; break;
        case U'ま': i_row = U'み'; break;
        case U'ら': i_row = U'り'; break;
        case U'わ': i_row = U'い'; break;
      }
      if (i_row != 0) {
        *out = Chop(rest, suf + 1);
        out->push_back(i_row);
        *out += polite_suf;
        return true;
      }
    }
    if (before == U'く') {
      *out = rest + U"です";
      return true;
    }
    return false;
  }
  // Volitional ichidan: 食べよう -> 食べましょう
  if (EndsWith(rest, U"よう") && rest.size() >= 3 &&
      In(rest[rest.size() - 3], kRowE)) {
    *out = Chop(rest, 2) + U"ましょう";
    return true;
  }
  // 形容詞 (い) : the word before い is not a verb stem.
  if (rest.back() == U'い' && rest.size() >= 2) {
    const char32_t p = rest[rest.size() - 2];
    if (IsKanji(p) || In(p, kRowA) || In(p, kRowU) || In(p, kRowO) ||
        p == U'し' || p == U'い') {
      *out = rest + U"です";
      return true;
    }
    return false;
  }
  // Dictionary form verb.
  const Stem stem = StemFromDict(rest);
  if (stem.vc != VC::kUnknown) {
    // Reject words that are not verbs by their tail.
    if (EndsWithAny(rest, {U"ょう", U"ゅう", U"よう"})) return false;
    *out = PoliteForm(stem, Form::kNonPast);
    return true;
  }
  return false;
}

// Polite -> plain for the final clause. `junior` adds a soft "ね" where an
// order or request would sound curt.
bool PlainRest(const U& rest, bool junior, U* out) {
  if (rest.empty()) return false;
  struct Fix {
    U from;
    U to;
    U junior_to;
  };
  static const Fix kFixed[] = {
      {U"ありがとうございました", U"ありがとう", U"ありがとう"},
      {U"ありがとうございます", U"ありがとう", U"ありがとう"},
      {U"よろしくお願いいたします", U"よろしく", U"よろしくね"},
      {U"よろしくお願いします", U"よろしく", U"よろしくね"},
      {U"お願いいたします", U"お願い", U"お願いね"},
      {U"お願いします", U"お願い", U"お願いね"},
      {U"申し訳ございませんでした", U"ごめん", U"ごめんね"},
      {U"申し訳ありませんでした", U"ごめん", U"ごめんね"},
      {U"申し訳ございません", U"ごめん", U"ごめんね"},
      {U"申し訳ありません", U"ごめん", U"ごめんね"},
      {U"すみません", U"ごめん", U"ごめんね"},
      {U"すみませんでした", U"ごめん", U"ごめんね"},
      {U"ごめんなさい", U"ごめん", U"ごめんね"},
      {U"お疲れ様です", U"おつかれ", U"おつかれさま"},
      {U"お疲れ様でした", U"おつかれ", U"おつかれさま"},
      {U"承知いたしました", U"わかった", U"わかったよ"},
      {U"承知しました", U"わかった", U"わかったよ"},
      {U"かしこまりました", U"わかった", U"わかったよ"},
      {U"分かりました", U"わかった", U"わかったよ"},
      {U"わかりました", U"わかった", U"わかったよ"},
      {U"了解しました", U"了解", U"了解"},
      {U"了解です", U"了解", U"了解"},
      {U"ではありませんでした", U"じゃなかった", U"じゃなかったよ"},
      {U"ではありません", U"じゃない", U"じゃないよ"},
      {U"ではないです", U"じゃない", U"じゃないよ"},
      {U"ありませんでした", U"なかった", U"なかったよ"},
      {U"ありません", U"ない", U"ないよ"},
      {U"ございました", U"あった", U"あったよ"},
      {U"ございます", U"ある", U"あるよ"},
      {U"ておりません", U"ていない", U"ていないよ"},
      {U"ておりました", U"ていた", U"ていたよ"},
      {U"ております", U"ている", U"ているよ"},
      {U"ていません", U"ていない", U"ていないよ"},
      {U"ていました", U"ていた", U"ていたよ"},
      {U"ています", U"ている", U"ているよ"},
      {U"いたしました", U"した", U"したよ"},
      {U"いたします", U"する", U"するね"},
      {U"てください", U"て", U"てね"},
      {U"でしょう", U"だろう", U"だろう"},
      {U"でした", U"だった", U"だったよ"},
  };
  for (const Fix& f : kFixed) {
    if (EndsWith(rest, f.from)) {
      *out = Chop(rest, f.from.size()) + (junior ? f.junior_to : f.to);
      return true;
    }
  }
  if (EndsWith(rest, U"です")) {
    const U head = Chop(rest, 2);
    if (EndsWith(head, U"幸い")) {
      *out = head + U"だ";
    } else if (!head.empty() && (head.back() == U'い' || EndsWith(head, U"かった"))) {
      *out = head;  // おいしいです -> おいしい, 楽しかったです -> 楽しかった
    } else {
      *out = head + U"だ";
    }
    return true;
  }
  struct Suf {
    const char32_t* text;
    Form form;
  };
  static const Suf kSufs[] = {{U"ませんでした", Form::kNegPast},
                              {U"ません", Form::kNegative},
                              {U"ました", Form::kPast},
                              {U"ましょう", Form::kVolitional},
                              {U"ます", Form::kNonPast}};
  for (const Suf& s : kSufs) {
    const U suf = s.text;
    if (!EndsWith(rest, suf)) continue;
    const U stem_text = Chop(rest, suf.size());
    // "ます" is also a noun ending (升, 枡): need at least one char.
    if (stem_text.empty()) return false;
    // Honorific verbs have no plain form in this table.
    if (EndsWithAny(stem_text, {U"いらっしゃい", U"おっしゃい", U"なさい",
                                U"ござい", U"ください"})) {
      return false;
    }
    const Stem stem = ClassifyStem(stem_text);
    if (stem.vc == VC::kUnknown) return false;
    U plain;
    if (!PlainForm(stem, s.form, &plain)) return false;
    *out = plain;
    return true;
  }
  return false;
}

// ------------------------------------------------------------- sentences
struct Piece {
  U body;
  U punct;  // 。！？!? and the rest up to the next body
};

bool IsEnd(char32_t c) {
  return c == U'。' || c == U'！' || c == U'？' || c == U'!' || c == U'?' ||
         c == U'\n' || c == U'．';
}

std::vector<Piece> Split(const U& text) {
  std::vector<Piece> out;
  size_t i = 0;
  while (i < text.size()) {
    Piece p;
    while (i < text.size() && !IsEnd(text[i])) p.body.push_back(text[i++]);
    while (i < text.size() && IsEnd(text[i])) p.punct.push_back(text[i++]);
    out.push_back(std::move(p));
  }
  return out;
}

U Join(const std::vector<Piece>& pieces) {
  U out;
  for (const Piece& p : pieces) {
    out += p.body;
    out += p.punct;
  }
  return out;
}

// Applies `fn(body, &new_body, punct)` to each piece; true if any changed.
template <typename Fn>
bool MapPieces(std::vector<Piece>* pieces, Fn fn) {
  bool changed = false;
  for (Piece& p : *pieces) {
    if (p.body.empty()) continue;
    U nb;
    if (fn(p.body, &nb, &p.punct) && nb != p.body) {
      p.body = nb;
      changed = true;
    }
  }
  return changed;
}

bool HasQuestionPunct(const U& punct) {
  return Contains(punct, U"？") || Contains(punct, U"?");
}

// Sentence-final particle handling. Returns the tail kept after conversion.
U SplitTail(U* body, bool polite_side) {
  static const char32_t* const kKeep[] = {U"よね", U"ね", U"よ"};
  for (const char32_t* t : kKeep) {
    const U tail = t;
    if (EndsWith(*body, tail) && body->size() > tail.size()) {
      const U rest = Chop(*body, tail.size());
      if (polite_side ? LooksPolite(rest) : !LooksPolite(rest)) {
        // The plain side must not cut a word such as "そうだよね" wrongly;
        // the rest is converted as a whole anyway.
        *body = rest;
        return tail;
      }
    }
  }
  return U();
}

bool ToPoliteBody(const U& body_in, U* out, U* punct) {
  U body = body_in;
  // Plain question: 行くの？ -> 行きますか？
  bool question_no = false;
  if (HasQuestionPunct(*punct) && EndsWith(body, U"の") && body.size() > 1) {
    body = Chop(body, 1);
    question_no = true;
  }
  U tail = SplitTail(&body, /*polite_side=*/false);
  // Drop coarse particles.
  if (tail.empty() && !body.empty() &&
      In(body.back(), U"ぞぜさわな") && body.size() > 2 &&
      !EndsWith(body, U"ない") && !EndsWith(body, U"たな")) {
    // "行くぞ" -> "行きます": the particle is dropped. Only when the rest is
    // a form the rules know.
    U probe;
    if (PoliteRest(Chop(body, 1), &probe)) body = Chop(body, 1);
  }
  U polite;
  if (!PoliteRest(body, &polite)) return false;
  if (question_no) polite += U"か";
  *out = polite + tail;
  return true;
}

bool ToPlainBody(const U& body_in, bool junior, U* out, U* punct) {
  U body = body_in;
  bool question = false;
  // ですか / ますか / ませんか
  if (EndsWith(body, U"か") && body.size() > 2 &&
      !EndsWith(body, U"でしょうか")) {
    const U rest = Chop(body, 1);
    if (LooksPolite(rest)) {
      body = rest;
      question = true;
    }
  }
  if (EndsWith(body, U"でしょうか")) {
    *out = Chop(body, 5) + U"かな";
    return true;
  }
  const U tail = SplitTail(&body, /*polite_side=*/true);
  U plain;
  if (!PlainRest(body, junior, &plain)) return false;
  if (question) {
    // 行きますか -> 行くの？, ですか -> なの？
    if (EndsWith(plain, U"だ")) {
      plain = Chop(plain, 1) + U"なの";
    } else if (EndsWith(plain, U"ない") && EndsWith(body, U"ません")) {
      // 行きませんか -> 行かない？ (an invitation)
    } else {
      plain += U"の";
    }
    if (punct->empty() || *punct == U"。") *punct = U"？";
  }
  *out = plain + tail;
  return true;
}

// ----------------------------------------------------------- replacements
using Table = std::vector<std::pair<U, U>>;

// One pass, longest pattern first at each position; an identity row protects
// a phrase from the shorter rows inside it.
U ReplaceMany(const U& text, const Table& table_in) {
  Table table = table_in;
  std::stable_sort(table.begin(), table.end(),
                   [](const auto& a, const auto& b) {
                     return a.first.size() > b.first.size();
                   });
  U out;
  size_t i = 0;
  while (i < text.size()) {
    bool done = false;
    for (const auto& e : table) {
      if (e.first.empty()) continue;
      if (text.compare(i, e.first.size(), e.first) == 0) {
        out += e.second;
        i += e.first.size();
        done = true;
        break;
      }
    }
    if (!done) out.push_back(text[i++]);
  }
  return out;
}

const char32_t* const kSahenNouns[] = {
    U"確認", U"連絡", U"報告", U"相談", U"送付", U"提出", U"対応", U"検討",
    U"調整", U"準備", U"共有", U"返信", U"返答", U"回答", U"説明", U"案内",
    U"手配", U"依頼", U"参加", U"出席", U"欠席", U"訪問", U"作成", U"修正",
    U"変更", U"送信", U"納品", U"発送", U"決定", U"承認", U"予約", U"質問",
    U"紹介", U"反映", U"更新", U"延期", U"中止", U"到着", U"出発", U"開始",
    U"終了", U"完了", U"持参", U"手続"};

void AddSahen(Table* t, bool honorific_subject) {
  for (const char32_t* n : kSahenNouns) {
    const U noun = n;
    if (honorific_subject) {
      t->push_back({U"ご" + noun + U"します", U"ご" + noun + U"になります"});
      t->push_back({noun + U"します", U"ご" + noun + U"になります"});
      t->push_back({noun + U"しました", U"ご" + noun + U"になりました"});
      t->push_back({noun + U"しています", U"ご" + noun + U"されています"});
    } else {
      t->push_back({U"ご" + noun + U"します", U"ご" + noun + U"いたします"});
      t->push_back({noun + U"します", noun + U"いたします"});
      t->push_back({noun + U"しました", noun + U"いたしました"});
      t->push_back({noun + U"しません", noun + U"いたしません"});
      t->push_back({noun + U"しています", noun + U"しております"});
    }
    t->push_back({noun + U"してください", U"ご" + noun + U"ください"});
    t->push_back({U"ご" + noun + U"ください", U"ご" + noun + U"ください"});
  }
}

const Table& CommonKeigoTable() {
  static const Table* t = new Table{
      {U"ありがとうございます", U"ありがとうございます"},
      {U"ありがとうございました", U"ありがとうございました"},
      {U"よろしくお願いいたします", U"よろしくお願いいたします"},
      {U"お願いいたします", U"お願いいたします"},
      {U"お願いします", U"お願いいたします"},
      {U"了解しました", U"承知いたしました"},
      {U"了解です", U"承知いたしました"},
      {U"分かりました", U"承知いたしました"},
      {U"わかりました", U"承知いたしました"},
      {U"すみません", U"申し訳ございません"},
      {U"ごめんなさい", U"申し訳ございません"},
      {U"申し訳ありません", U"申し訳ございません"},
      {U"どうですか", U"いかがでしょうか"},
      {U"どうでしょうか", U"いかがでしょうか"},
      {U"いいですか", U"よろしいでしょうか"},
      {U"大丈夫ですか", U"問題ございませんでしょうか"},
      {U"てください", U"ていただけますでしょうか"},
      {U"てもらえますか", U"ていただけますでしょうか"},
      {U"ですが", U"ですが"},
      {U"後で", U"後ほど"},
      {U"あとで", U"後ほど"},
      {U"ちょっと", U"少々"},
      {U"すごく", U"大変"},
      {U"とても", U"大変"},
      {U"ですよ", U"です"},
  };
  return *t;
}

const Table& HumbleTable() {
  static const Table* t = [] {
    Table* x = new Table{
        {U"見ます", U"拝見します"},
        {U"見ました", U"拝見しました"},
        {U"見てください", U"ご覧ください"},
        {U"行きます", U"伺います"},
        {U"行きました", U"伺いました"},
        {U"聞きます", U"伺います"},
        {U"聞きました", U"伺いました"},
        {U"言います", U"申します"},
        {U"言いました", U"申しました"},
        {U"もらいます", U"いただきます"},
        {U"もらいました", U"いただきました"},
        {U"もらえますか", U"いただけますか"},
        {U"あげます", U"差し上げます"},
        {U"あげました", U"差し上げました"},
        {U"ていません", U"ておりません"},
        {U"ていました", U"ておりました"},
        {U"ています", U"ております"},
        {U"にいます", U"におります"},
        {U"にいました", U"におりました"},
        {U"伺います", U"伺います"},
        {U"伺いました", U"伺いました"},
        {U"申します", U"申します"},
        {U"申しました", U"申しました"},
        {U"拝見します", U"拝見します"},
        {U"拝見しました", U"拝見しました"},
        {U"ますよ", U"ます"},
        {U"ましたよ", U"ました"},
        {U"思います", U"存じます"},
        {U"知りません", U"存じません"},
        {U"知っています", U"存じております"},
        {U"会います", U"お目にかかります"},
        {U"来ます", U"参ります"},
        {U"来ました", U"参りました"},
    };
    AddSahen(x, false);
    return x;
  }();
  return *t;
}

const Table& RespectTable() {
  static const Table* t = [] {
    Table* x = new Table{
        {U"見ます", U"ご覧になります"},
        {U"見ました", U"ご覧になりました"},
        {U"言います", U"おっしゃいます"},
        {U"言いました", U"おっしゃいました"},
        {U"来ます", U"いらっしゃいます"},
        {U"来ました", U"いらっしゃいました"},
        {U"行きます", U"いらっしゃいます"},
        {U"行きました", U"いらっしゃいました"},
        {U"食べます", U"召し上がります"},
        {U"食べました", U"召し上がりました"},
        {U"くれます", U"くださいます"},
        {U"くれました", U"くださいました"},
        {U"知っています", U"ご存じです"},
        {U"ていません", U"ていらっしゃいません"},
        {U"ていました", U"ていらっしゃいました"},
        {U"ています", U"ていらっしゃいます"},
        {U"にいます", U"にいらっしゃいます"},
        {U"にいました", U"にいらっしゃいました"},
        {U"ますよ", U"ます"},
        {U"ましたよ", U"ました"},
    };
    AddSahen(x, true);
    // Requests stay requests.
    for (const char32_t* n : kSahenNouns) {
      const U noun = n;
      x->push_back({noun + U"してください", U"ご" + noun + U"ください"});
    }
    return x;
  }();
  return *t;
}

const Table& DeKeigoTable() {
  static const Table* t = new Table{
      {U"ありがとうございます", U"ありがとうございます"},
      {U"ありがとうございました", U"ありがとうございました"},
      {U"承知いたしました", U"了解です"},
      {U"承知しました", U"了解です"},
      {U"かしこまりました", U"了解です"},
      {U"よろしくお願いいたします", U"よろしくお願いします"},
      {U"お願いいたします", U"お願いします"},
      {U"いたします", U"します"},
      {U"いたしました", U"しました"},
      {U"致します", U"します"},
      {U"ておりません", U"ていません"},
      {U"ておりました", U"ていました"},
      {U"ております", U"ています"},
      {U"おります", U"います"},
      {U"おりました", U"いました"},
      {U"でしょうか", U"ですか"},
      {U"ございません", U"ありません"},
      {U"拝見しました", U"見ました"},
      {U"拝見します", U"見ます"},
      {U"申しました", U"言いました"},
      {U"申します", U"言います"},
      {U"存じません", U"知りません"},
      {U"存じております", U"知っています"},
      {U"存じます", U"思います"},
      {U"いただけますでしょうか", U"もらえますか"},
      {U"いただけますか", U"もらえますか"},
      {U"くださいませ", U"ください"},
      {U"申し訳ございません", U"すみません"},
      {U"申し訳ありません", U"すみません"},
      {U"恐れ入りますが", U"すみませんが"},
      {U"いかがでしょうか", U"どうですか"},
      {U"よろしいでしょうか", U"いいですか"},
      {U"後ほど", U"あとで"},
      {U"少々", U"ちょっと"},
  };
  return *t;
}

const Table& ShortTable() {
  static const Table* t = new Table{
      {U"することができません", U"できません"},
      {U"することができます", U"できます"},
      {U"することができました", U"できました"},
      {U"することができない", U"できない"},
      {U"することができる", U"できる"},
      {U"することが出来ます", U"できます"},
      {U"することが可能です", U"できます"},
      {U"させていただきたいと思います", U"したいです"},
      {U"させていただきます", U"します"},
      {U"させていただきました", U"しました"},
      {U"させて頂きます", U"します"},
      {U"いただけますと幸いです", U"ください"},
      {U"いただけると幸いです", U"ください"},
      {U"いただけますと助かります", U"ください"},
      {U"いただけると助かります", U"ください"},
      {U"お忙しいところ恐れ入りますが", U"恐れ入りますが"},
      {U"お忙しいところ申し訳ございませんが", U"恐れ入りますが"},
      {U"お忙しい中恐縮ですが", U"恐縮ですが"},
      {U"大変申し訳ございません", U"申し訳ありません"},
      {U"誠に申し訳ございません", U"申し訳ありません"},
      {U"申し訳ございません", U"申し訳ありません"},
      {U"大変お世話になっております", U"お世話になっております"},
      {U"お世話になっております", U"お世話になっております"},
      {U"お願い申し上げます", U"お願いします"},
      {U"というふうに", U"と"},
      {U"と思っております", U"と思います"},
      {U"しているところです", U"しています"},
      {U"でございます", U"です"},
      {U"いたしております", U"しています"},
      {U"ちょっと", U""},
      {U"とても", U""},
      {U"すごく", U""},
      {U"本当に", U""},
      {U"非常に", U""},
      {U"かなり", U""},
      {U"めちゃくちゃ", U""},
      {U"めっちゃ", U""},
  };
  return *t;
}

U StripLeadingFiller(const U& body) {
  static const char32_t* const kFillers[] = {
      U"えっと、", U"えーと、", U"ええと、", U"あの、", U"その、", U"まあ、",
      U"なんか、", U"うーん、", U"とりあえず、", U"一応、", U"ちなみに、"};
  for (const char32_t* f : kFillers) {
    const U filler = f;
    if (StartsWith(body, filler) && body.size() > filler.size()) {
      return body.substr(filler.size());
    }
  }
  return body;
}

// ---------------------------------------------------------- the styles
U RewritePolite(const U& text) {
  std::vector<Piece> pieces = Split(text);
  const bool changed = MapPieces(
      &pieces, [](const U& body, U* out, U* punct) {
        return ToPoliteBody(body, out, punct);
      });
  return changed ? Join(pieces) : U();
}

U RewriteCasual(const U& text, bool junior) {
  std::vector<Piece> pieces = Split(text);
  const bool changed = MapPieces(
      &pieces, [junior](const U& body, U* out, U* punct) {
        return ToPlainBody(body, junior, out, punct);
      });
  return changed ? Join(pieces) : U();
}

U RewriteShort(const U& text) {
  std::vector<Piece> pieces = Split(text);
  MapPieces(&pieces, [](const U& body, U* out, U*) {
    U b = StripLeadingFiller(body);
    b = ReplaceMany(b, ShortTable());
    // Doubled commas left by a removal.
    U cleaned;
    for (char32_t c : b) {
      if (c == U'、' && !cleaned.empty() && cleaned.back() == U'、') continue;
      cleaned.push_back(c);
    }
    if (!cleaned.empty() && cleaned.front() == U'、') cleaned.erase(0, 1);
    *out = cleaned;
    return !cleaned.empty();
  });
  const U result = Join(pieces);
  return result.size() < text.size() ? result : U();
}

bool HasHonorificSubject(const U& body) {
  static const char32_t* const kWords[] = {
      U"部長", U"課長", U"社長", U"先生", U"様", U"お客様", U"取締役", U"専務",
      U"常務", U"代表", U"室長", U"所長", U"局長", U"次長", U"係長", U"教授",
      U"店長", U"会長"};
  for (const char32_t* w : kWords) {
    const U word = w;
    size_t pos = body.find(word);
    while (pos != U::npos) {
      const size_t after = pos + word.size();
      // ～さん / ～様 after the title, then は / が / も.
      size_t k = after;
      if (k < body.size() && (body[k] == U'さ') && k + 1 < body.size() &&
          body[k + 1] == U'ん') {
        k += 2;
      }
      if (k < body.size() && In(body[k], U"はがも")) return true;
      pos = body.find(word, pos + 1);
    }
  }
  return false;
}

U RewriteBoss(const U& text) {
  // 1. Make it polite first (what the rules do not know stays as typed).
  const U polite = RewritePolite(text);
  const U base = polite.empty() ? text : polite;
  std::vector<Piece> pieces = Split(base);
  bool changed = !polite.empty();
  for (Piece& p : pieces) {
    if (p.body.empty()) continue;
    const bool honorific = HasHonorificSubject(p.body);
    Table table = honorific ? RespectTable() : HumbleTable();
    for (const auto& e : CommonKeigoTable()) table.push_back(e);
    // The humble rows must not fire when the honorific rows should; and the
    // common "てください" row is a request to the reader: always fine.
    const U nb = ReplaceMany(p.body, table);
    if (nb != p.body) {
      p.body = nb;
      changed = true;
    }
  }
  if (!changed) return U();
  const U result = Join(pieces);
  return result == text ? U() : result;
}

U RewritePeer(const U& text) {
  const U polite = RewritePolite(text);
  const U base = polite.empty() ? text : polite;
  std::vector<Piece> pieces = Split(base);
  bool changed = !polite.empty();
  for (Piece& p : pieces) {
    const U nb = ReplaceMany(p.body, DeKeigoTable());
    if (nb != p.body) {
      p.body = nb;
      changed = true;
    }
  }
  if (!changed) return U();
  const U result = Join(pieces);
  return result == text ? U() : result;
}

// Register of the whole text: true when every sentence the rules can read
// is already polite.
bool TextIsPolite(const U& text) {
  const std::vector<Piece> pieces = Split(text);
  bool any = false;
  for (const Piece& p : pieces) {
    if (p.body.empty()) continue;
    U b = p.body;
    U tail = SplitTail(&b, true);
    (void)tail;
    if (LooksPolite(b) || LooksPolite(p.body)) any = true;
  }
  return any;
}

std::mutex& ProviderMutex() {
  static std::mutex* m = new std::mutex();
  return *m;
}
std::shared_ptr<ExternalProvider>& Provider() {
  static std::shared_ptr<ExternalProvider>* p =
      new std::shared_ptr<ExternalProvider>();
  return *p;
}

}  // namespace

const char* StyleLabel(Style style) {
  switch (style) {
    case Style::kPolite: return "ていねいに";
    case Style::kCasual: return "くだけて";
    case Style::kShort: return "短く";
    case Style::kBoss: return "上司へ";
    case Style::kPeer: return "同僚へ";
    case Style::kJunior: return "後輩へ";
  }
  return "";
}

bool LooksLikeSentence(const std::string& text) {
  const U u = Decode(text);
  if (u.size() < 6 || u.size() > 400) return false;
  size_t japanese = 0;
  for (char32_t c : u) {
    if (c >= 0x3040 || IsKanji(c)) ++japanese;
  }
  // Mostly ASCII (URL, e-mail, code): not a sentence to rewrite.
  return japanese * 2 >= u.size();
}

Style GuessStyle(const std::string& text, const Context& context,
                 std::string* reason) {
  const U u = Decode(text);
  if (reason != nullptr) reason->clear();
  auto set_reason = [&](const std::string& r) {
    if (reason != nullptr) *reason = r;
  };
  static const char* const kBossWords[] = {
      "部長", "課長", "社長", "先生", "お客様", "御社", "貴社", "ご担当",
      "取締役", "専務", "常務", "教授", "店長", "次長"};
  for (const char* w : kBossWords) {
    if (Contains(u, Decode(w))) {
      set_reason(std::string("文中の「") + w + "」");
      return Style::kBoss;
    }
  }
  if (Contains(u, U"様")) {
    set_reason("文中の「様」");
    return Style::kBoss;
  }
  static const char* const kJuniorWords[] = {"後輩", "くん", "ちゃん"};
  for (const char* w : kJuniorWords) {
    if (Contains(u, Decode(w))) {
      set_reason(std::string("文中の「") + w + "」");
      return Style::kJunior;
    }
  }
  if (Contains(u, U"さん")) {
    set_reason("文中の「さん」");
    return Style::kPeer;
  }
  // Topic and register of the text.
  static const char* const kBusinessWords[] = {
      "会議", "資料", "納期", "見積", "請求", "提案", "打ち合わせ", "打合せ",
      "議事録", "お世話になっております", "ご確認", "お願いいたします", "契約"};
  static const char* const kCasualWords[] = {"笑", "ゲーム", "ライブ", "推し",
                                             "草", "ww", "やばい", "マジ"};
  bool business = false;
  bool casual_topic = false;
  for (const char* w : kBusinessWords) {
    if (Contains(u, Decode(w))) business = true;
  }
  for (const char* w : kCasualWords) {
    if (Contains(u, Decode(w))) casual_topic = true;
  }
  for (const std::string& t : context.topic_words) {
    const U tu = Decode(t);
    for (const char* w : kBusinessWords) {
      if (tu == Decode(w)) business = true;
    }
  }
  const bool polite_text = TextIsPolite(u);
  if (context.app_tone == "polite") {
    set_reason("使っているアプリの口調");
    return polite_text ? Style::kBoss : Style::kPolite;
  }
  if (context.app_tone == "casual") {
    set_reason("使っているアプリの口調");
    return polite_text ? Style::kCasual : Style::kShort;
  }
  if (context.app_tone == "instruction") {
    set_reason("使っているアプリの口調");
    return Style::kShort;
  }
  if (business) {
    set_reason("話題");
    return polite_text ? Style::kBoss : Style::kPolite;
  }
  if (casual_topic) {
    set_reason("話題");
    return polite_text ? Style::kCasual : Style::kJunior;
  }
  set_reason("文の口調");
  return polite_text ? Style::kCasual : Style::kPolite;
}

std::string RewriteAs(Style style, const std::string& text) {
  const U u = Decode(text);
  if (u.empty()) return "";
  U result;
  switch (style) {
    case Style::kPolite: result = RewritePolite(u); break;
    case Style::kCasual: result = RewriteCasual(u, false); break;
    case Style::kShort: result = RewriteShort(u); break;
    case Style::kBoss: result = RewriteBoss(u); break;
    case Style::kPeer: result = RewritePeer(u); break;
    case Style::kJunior: result = RewriteCasual(u, true); break;
  }
  if (result.empty() || result == u) return "";
  return Encode(result);
}

void SetExternalProvider(std::shared_ptr<ExternalProvider> provider) {
  std::lock_guard<std::mutex> lock(ProviderMutex());
  Provider() = std::move(provider);
}

std::vector<Suggestion> Suggest(const std::string& text,
                                const Context& context) {
  std::vector<Suggestion> out;
  if (!LooksLikeSentence(text)) return out;
  std::string reason;
  const Style guessed = GuessStyle(text, context, &reason);
  static const Style kOrder[] = {Style::kPolite, Style::kCasual, Style::kShort,
                                 Style::kBoss,   Style::kPeer,   Style::kJunior};
  std::vector<Style> order;
  order.push_back(guessed);
  for (Style s : kOrder) {
    if (s != guessed) order.push_back(s);
  }
  std::vector<std::string> seen;
  seen.push_back(text);
  for (Style s : order) {
    const std::string value = RewriteAs(s, text);
    if (value.empty()) continue;
    if (std::find(seen.begin(), seen.end(), value) != seen.end()) continue;
    seen.push_back(value);
    Suggestion sg;
    sg.style = s;
    sg.value = value;
    sg.recommended = (s == guessed);
    sg.description = std::string("書き換え：") + StyleLabel(s);
    if (sg.recommended) {
      sg.description += reason.empty() ? "（おすすめ）"
                                       : "（おすすめ・" + reason + "）";
    }
    out.push_back(std::move(sg));
  }
  std::shared_ptr<ExternalProvider> provider;
  {
    std::lock_guard<std::mutex> lock(ProviderMutex());
    provider = Provider();
  }
  if (provider != nullptr) {
    std::vector<Suggestion> extra;
    if (provider->Rewrite(text, context, &extra)) {
      std::vector<Suggestion> merged;
      for (Suggestion& e : extra) {
        if (e.value.empty() || e.value == text) continue;
        merged.push_back(std::move(e));
      }
      for (Suggestion& e : out) merged.push_back(std::move(e));
      out = std::move(merged);
    }
  }
  return out;
}

}  // namespace mozc::rewrite
