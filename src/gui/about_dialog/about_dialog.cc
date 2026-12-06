// Copyright 2010-2021, Google Inc.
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

#include "gui/about_dialog/about_dialog.h"

#include <QtGui>
#include <algorithm>
#include <memory>
#include <string>

#include "base/file_util.h"
#include "base/process.h"
#include "base/run_level.h"
#include "base/sakiyomi_update.h"
#include "base/system_util.h"
#include "base/version.h"
#include "base/zenz_stats.h"
#include "config/config_handler.h"
#include "protocol/config.pb.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "gui/base/util.h"

namespace mozc {
namespace gui {
namespace {

void defaultLinkActivated(const QString &str) {
  QByteArray utf8 = str.toUtf8();
  Process::OpenBrowser(std::string(utf8.data(), utf8.length()));
}

inline void Replace(QString &str, const char pattern[], const char repl[]) {
  str.replace(QLatin1String(pattern), QLatin1String(repl));
}

inline void Replace(QString &str, const char pattern[], const QString &repl) {
  str.replace(QLatin1String(pattern), repl);
}

QString ReplaceString(const QString &str) {
  QString replaced(str);
  Replace(replaced, "[ProductName]", GuiUtil::ProductName());

#ifdef GOOGLE_JAPANESE_INPUT_BUILD
  Replace(replaced, "[ProductUrl]", "https://www.google.co.jp/ime/");
  Replace(replaced, "[ForumUrl]",
          "https://support.google.com/gboard/community?hl=ja");
  Replace(replaced, "[ForumName]", QObject::tr("product forum"));
#else  // GOOGLE_JAPANESE_INPUT_BUILD
  Replace(replaced, "[ProductUrl]", "https://github.com/koyasi777/mozkey");
  Replace(replaced, "[ForumUrl]", "https://github.com/koyasi777/mozkey/issues");
  Replace(replaced, "[ForumName]", QObject::tr("issues"));
#endif  // GOOGLE_JAPANESE_INPUT_BUILD

  const std::string credit_filepath =
      FileUtil::JoinPath(SystemUtil::GetDocumentDirectory(), "credits_en.html");
  Replace(replaced, "credits_en.html", credit_filepath.c_str());

  return replaced;
}

// sakiyomi: a line that says whether the Zenz correction can run, and if not,
// why. It checks the installed files, the settings and whether the scorer
// process is up (it starts on the first conversion, so "waiting" is normal).
QString ZenzStatusLine() {
#ifdef _WIN32
  const std::shared_ptr<const config::Config> config =
      config::ConfigHandler::GetSharedConfig();
  const std::string dir = SystemUtil::GetServerDirectory();
  const auto exists = [&](const char *name) {
    return FileUtil::FileExists(FileUtil::JoinPath(dir, name)).ok();
  };
  QString state;
  if (!config->use_zenz_live_correction()) {
    state = QString::fromUtf8("停止（設定でオフ）");
  } else if (!config->use_live_conversion()) {
    state = QString::fromUtf8("停止（ライブ変換がオフ）");
  } else if (!exists("mozc_zenz_scorer.exe")) {
    state = QString::fromUtf8("停止（mozc_zenz_scorer.exe が見つかりません）");
  } else if (!exists("llama-server.exe")) {
    state = QString::fromUtf8("停止（llama-server.exe が見つかりません）");
  } else if (!exists("models\\zenz-v3.2-small-Q5_K_M.gguf")) {
    state = QString::fromUtf8("停止（モデルファイルが見つかりません）");
  } else if (::WaitNamedPipeW(L"\\\\.\\pipe\\mozc_zenz_scorer", 0) ||
             ::GetLastError() == ERROR_SEM_TIMEOUT) {
    state = QString::fromUtf8("動作中（スコアラーに接続できます）");
  } else {
    state = QString::fromUtf8("待機中（最初の変換で起動します）");
  }
  // Why Zenz did or did not change a conversion (counts of reason codes
  // since the IME process started; no typed text).
  QString counts;
  const std::string summary = zenz_stats::ReadSummary();
  if (!summary.empty()) {
    int shown = 0;
    size_t pos = 0;
    while (pos < summary.size() && shown < 4) {
      size_t nl = summary.find('\n', pos);
      if (nl == std::string::npos) nl = summary.size();
      counts += QString::fromUtf8(shown == 0 ? " / 直近の結果: " : ", ") +
                QString::fromUtf8(summary.substr(pos, nl - pos).c_str());
      pos = nl + 1;
      ++shown;
    }
  }
  return QString::fromUtf8("<br><small>Zenz: ") + state + counts +
         QString::fromUtf8("</small>");
#else
  return QString();
#endif
}

void SetLabelText(QLabel *label) {
  label->setText(ReplaceString(label->text()));
}
}  // namespace

AboutDialog::AboutDialog(QWidget *parent)
    : QDialog(parent), callback_(nullptr) {
  setupUi(this);
  setWindowFlags(Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint);
  setWindowModality(Qt::NonModal);
  QPalette window_palette;
  window_palette.setColor(QPalette::Window, QColor(255, 255, 255));
  window_palette.setColor(QPalette::WindowText, QColor(0, 0, 0));
  setPalette(window_palette);
  setAutoFillBackground(true);
#ifdef GOOGLE_JAPANESE_INPUT_BUILD
  const std::string version_info = "(" + Version::GetMozcVersion() + ")";
#else  // GOOGLE_JAPANESE_INPUT_BUILD
  const std::string version_info = Version::GetMozkeyReleaseVersion();
#endif  // GOOGLE_JAPANESE_INPUT_BUILD
#ifndef GOOGLE_JAPANESE_INPUT_BUILD
  // sakiyomi: version, build id and where it comes from.
  const QString about_text =
      QString::fromUtf8("sakiyomi ") + QLatin1String(version_info.c_str()) +
      QString::fromUtf8("  (build ") +
      QLatin1String(sakiyomi_update::CurrentBuildId()) +
      QString::fromUtf8(")<br><small>本ソフトは Mozc / Mozkey（BSD-3）"
                        "をもとにしています</small>") +
      ZenzStatusLine();
  version_label->setTextFormat(Qt::RichText);
  version_label->setText(about_text);
#else
  version_label->setText(QLatin1String(version_info.c_str()));
#endif
  GuiUtil::ReplaceWidgetLabels(this);

  QPalette palette;
  palette.setColor(QPalette::Window, QColor(236, 233, 216));
  color_frame->setPalette(palette);
  color_frame->setAutoFillBackground(true);

  // change font size for product name
  QFont font = label->font();
#ifdef _WIN32
  font.setPointSize(22);
#endif  // _WIN32

#ifdef __APPLE__
  font.setPointSize(26);
#endif  // __APPLE__

  label->setFont(font);

  SetLabelText(label_terms);
  SetLabelText(label_credits);

  product_image_ =
      std::make_unique<QImage>(QLatin1String(":/product_logo.png"));
}

void AboutDialog::paintEvent(QPaintEvent *event) {
  // draw product logo
  QPainter painter(this);
  const QRect image_rect = product_image_->rect();
  // allow clipping on right / bottom borders
  const QRect draw_rect(std::max(5, width() - image_rect.width() - 15),
                        std::max(0, color_frame->y() - image_rect.height()),
                        image_rect.width(), image_rect.height());
  painter.drawImage(draw_rect, *product_image_);
}

void AboutDialog::SetLinkCallback(LinkCallbackInterface *callback) {
  callback_ = callback;
}

void AboutDialog::linkActivated(const QString &link) {
  // we don't activate the link if about dialog is running as root
  if (!RunLevel::IsValidClientRunLevel()) {
    return;
  }
  if (callback_ != nullptr) {
    callback_->linkActivated(link);
  } else {
    defaultLinkActivated(link);
  }
}

}  // namespace gui
}  // namespace mozc
