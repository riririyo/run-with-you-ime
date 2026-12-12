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


// sakiyomi: "打った文字の履歴を見る…". Shows, in time order, what was typed
// and what was deleted (deleted text in red with a line through it), read
// from typing_history.tsv, which the IME server writes only while the setting
// "打った文字と消した文字の履歴を残す" is on. The data part is in
// session/typing_history.h (tested on Linux); this file is only the window.

#ifndef MOZC_GUI_CONFIG_DIALOG_TYPING_HISTORY_DIALOG_H_
#define MOZC_GUI_CONFIG_DIALOG_TYPING_HISTORY_DIALOG_H_

#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QTextEdit>
#include <QTimer>
#include <QWidget>
#include <cstdint>
#include <memory>
#include <string>

#include "client/client_interface.h"

namespace mozc {
namespace gui {

// Plain widgets built in code; no Q_OBJECT (only lambdas are connected).
class TypingHistoryDialog : public QDialog {
 public:
  explicit TypingHistoryDialog(QWidget* parent);
  ~TypingHistoryDialog() override;

  // Opens the window and returns when it is closed.
  static void Run(QWidget* parent);

 private:
  void Refresh(bool force);
  void ClearHistory();

  QLabel* status_ = nullptr;
  QTextEdit* view_ = nullptr;
  QPushButton* clear_button_ = nullptr;
  QPushButton* close_button_ = nullptr;
  QTimer* timer_ = nullptr;
  std::unique_ptr<client::ClientInterface> client_;
  std::string last_data_;
  bool has_data_ = false;
  bool enabled_ = false;
  uint32_t minutes_ = 60;
};

}  // namespace gui
}  // namespace mozc

#endif  // MOZC_GUI_CONFIG_DIALOG_TYPING_HISTORY_DIALOG_H_
