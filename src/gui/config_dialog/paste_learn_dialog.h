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

// sakiyomi: "過去の文章を貼って覚えさせる…" in the sakiyomi tab of the settings
// dialog. The user pastes text they wrote; phrases go to Mozc's own user
// history (ADD_USER_HISTORY) and word pairs are merged into
// continuation_personal.tsv. The pasted text itself is not stored. The logic
// is in prediction/personal_text_import.h (tested on Linux); this file is only
// the window.

#ifndef MOZC_GUI_CONFIG_DIALOG_PASTE_LEARN_DIALOG_H_
#define MOZC_GUI_CONFIG_DIALOG_PASTE_LEARN_DIALOG_H_

#include <QDialog>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QWidget>
#include <memory>

#include "client/client_interface.h"

namespace mozc {
namespace gui {

// Plain widgets built in code; no Q_OBJECT (only lambdas are connected).
class PasteLearnDialog : public QDialog {
 public:
  explicit PasteLearnDialog(QWidget* parent);
  ~PasteLearnDialog() override;

  // Opens the dialog and returns when it is closed.
  static void Run(QWidget* parent);

 private:
  void Learn();

  QPlainTextEdit* editor_ = nullptr;
  QLabel* result_ = nullptr;
  QPushButton* learn_button_ = nullptr;
  QPushButton* close_button_ = nullptr;
  std::unique_ptr<client::ClientInterface> client_;
};

}  // namespace gui
}  // namespace mozc

#endif  // MOZC_GUI_CONFIG_DIALOG_PASTE_LEARN_DIALOG_H_
