// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
// sakiyomi: a small window that shows a one-line notice (for example
// "覚えました：かのじょ → 彼女（slack.exe）") near the text cursor for
// 1.5 seconds. It never takes the focus and lets the mouse through.

#ifndef MOZC_RENDERER_WIN32_NOTICE_WINDOW_H_
#define MOZC_RENDERER_WIN32_NOTICE_WINDOW_H_

#include <windows.h>
#include <atlbase.h>
#include <atlwin.h>

#include <string>

#include "protocol/renderer_command.pb.h"
#include "renderer/win32/win32_renderer_util.h"

namespace mozc::renderer::win32 {

using NoticeWindowTraits = ATL::CWinTraits<
    WS_POPUP | WS_DISABLED,
    WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE |
        WS_EX_TRANSPARENT>;

class NoticeWindow
    : public ATL::CWindowImpl<NoticeWindow, ATL::CWindow, NoticeWindowTraits> {
 public:
  DECLARE_WND_CLASS_EX(L"SakiyomiNoticeWindow", CS_SAVEBITS, COLOR_INFOBK);
  BEGIN_MSG_MAP(NoticeWindow)
    MESSAGE_HANDLER(WM_PAINT, OnPaint)
    MESSAGE_HANDLER(WM_ERASEBKGND, OnEraseBkgnd)
    MESSAGE_HANDLER(WM_TIMER, OnTimer)
  END_MSG_MAP()

  void Initialize(HWND owner);
  void Destroy();
  void Hide();
  // Shows command.output().notice() when it is set. Other commands do not
  // touch the window (it hides itself by timer).
  void OnUpdate(const commands::RendererCommand& command,
                const LayoutManager& layout);

  static constexpr UINT kDisplayMsec = 1500;

 private:
  LRESULT OnPaint(UINT, WPARAM, LPARAM, BOOL&);
  LRESULT OnEraseBkgnd(UINT, WPARAM, LPARAM, BOOL&);
  LRESULT OnTimer(UINT, WPARAM, LPARAM, BOOL&);
  HFONT CreateNoticeFont() const;

  std::wstring text_;
  UINT dpi_ = 96;
};

}  // namespace mozc::renderer::win32

#endif  // MOZC_RENDERER_WIN32_NOTICE_WINDOW_H_
