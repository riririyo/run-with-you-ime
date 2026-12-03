// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).

#include "renderer/win32/notice_window.h"

#include <windows.h>

#include <algorithm>
#include <string>

#include "base/win32/wide_char.h"
#include "protocol/commands.pb.h"
#include "protocol/renderer_command.pb.h"
#include "renderer/win32/win32_dpi_util.h"
#include "renderer/win32/win32_renderer_util.h"

namespace mozc::renderer::win32 {
namespace {
constexpr UINT_PTR kHideTimerId = 1;
constexpr BYTE kAlpha = 235;
}  // namespace

void NoticeWindow::Initialize(HWND owner) {
  if (!IsWindow()) Create(owner);
  if (IsWindow()) ShowWindow(SW_HIDE);
}

void NoticeWindow::Destroy() {
  if (IsWindow()) DestroyWindow();
}

void NoticeWindow::Hide() {
  if (IsWindow()) {
    KillTimer(kHideTimerId);
    ShowWindow(SW_HIDE);
  }
}

HFONT NoticeWindow::CreateNoticeFont() const {
  return ::CreateFontW(-::MulDiv(10, static_cast<int>(dpi_), 72), 0, 0, 0,
                       FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Yu Gothic UI");
}

void NoticeWindow::OnUpdate(const commands::RendererCommand& command,
                            const LayoutManager& layout) {
  if (!IsWindow() || !command.has_output() ||
      !command.output().has_notice() || command.output().notice().empty() ||
      !command.has_application_info()) {
    return;
  }
  POINT anchor{};
  int line_height = 0;
  if (!layout.GetCompositionTargetInPhysicalCoords(
          command.application_info(), 22, &anchor, &line_height)) {
    return;
  }
  RECT work{};
  if (!GetWorkingAreaFromPoint(anchor, &work)) return;
  dpi_ = GetDpiForPoint(anchor.x, anchor.y);
  text_ = ::mozc::win32::Utf8ToWide(command.output().notice());
  if (text_.size() > 80) text_.resize(80);

  SIZE size{};
  HDC dc = ::GetDC(m_hWnd);
  if (dc == nullptr) return;
  HFONT font = CreateNoticeFont();
  HGDIOBJ previous = font ? ::SelectObject(dc, font) : nullptr;
  ::GetTextExtentPoint32W(dc, text_.c_str(), static_cast<int>(text_.size()),
                          &size);
  if (previous) ::SelectObject(dc, previous);
  if (font) ::DeleteObject(font);
  ::ReleaseDC(m_hWnd, dc);

  const int pad_x = ::MulDiv(10, static_cast<int>(dpi_), 96);
  const int pad_y = ::MulDiv(5, static_cast<int>(dpi_), 96);
  const int width = size.cx + pad_x * 2;
  const int height = size.cy + pad_y * 2;
  // Above the line of text, so that it does not cover the candidate window
  // (which opens below).
  int x = anchor.x;
  int y = anchor.y - height - ::MulDiv(4, static_cast<int>(dpi_), 96);
  if (y < work.top) y = anchor.y + std::max(line_height, 1) + 2;
  x = std::clamp<int>(x, work.left, std::max<int>(work.left, work.right - width));
  y = std::clamp<int>(y, work.top, std::max<int>(work.top, work.bottom - height));

  ::SetLayeredWindowAttributes(m_hWnd, 0, kAlpha, LWA_ALPHA);
  SetWindowPos(HWND_TOPMOST, x, y, width, height,
               SWP_NOACTIVATE | SWP_SHOWWINDOW);
  Invalidate(TRUE);
  KillTimer(kHideTimerId);
  SetTimer(kHideTimerId, kDisplayMsec);
}

LRESULT NoticeWindow::OnTimer(UINT, WPARAM wparam, LPARAM, BOOL& handled) {
  if (wparam == kHideTimerId) {
    Hide();
    handled = TRUE;
    return 0;
  }
  handled = FALSE;
  return 0;
}

LRESULT NoticeWindow::OnEraseBkgnd(UINT, WPARAM, LPARAM, BOOL&) { return 1; }

LRESULT NoticeWindow::OnPaint(UINT, WPARAM, LPARAM, BOOL&) {
  PAINTSTRUCT ps{};
  HDC dc = BeginPaint(&ps);
  RECT client{};
  GetClientRect(&client);
  HBRUSH background = ::CreateSolidBrush(RGB(0x2b, 0x2d, 0x31));
  ::FillRect(dc, &client, background);
  ::DeleteObject(background);
  HFONT font = CreateNoticeFont();
  HGDIOBJ previous = font ? ::SelectObject(dc, font) : nullptr;
  ::SetBkMode(dc, TRANSPARENT);
  ::SetTextColor(dc, RGB(0xf2, 0xf2, 0xf2));
  ::DrawTextW(dc, text_.c_str(), static_cast<int>(text_.size()), &client,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  if (previous) ::SelectObject(dc, previous);
  if (font) ::DeleteObject(font);
  EndPaint(&ps);
  return 0;
}

}  // namespace mozc::renderer::win32
