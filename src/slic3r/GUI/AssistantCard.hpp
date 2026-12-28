#pragma once
// Selectable card with the name of a provider and whether it can be used.
#include "Widgets/StateColor.hpp"
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/window.h>
#include <functional>
#include <memory>

namespace Slic3r { namespace GUI {

class AssistantCard final : public wxWindow
{
public:
    enum class Status { Checking, Ready, Unavailable };

    AssistantCard(wxWindow *parent, const wxString &name, std::function<void()> on_click)
        : wxWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxFULL_REPAINT_ON_RESIZE | wxWANTS_CHARS, name), m_name(name), m_click(std::move(on_click))
    {
        SetLabel(name);
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(90, 50)));
        SetCursor(wxCursor(wxCURSOR_HAND));
        Bind(wxEVT_PAINT, [this](wxPaintEvent &) { paint(); });
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent &) { m_hover = true; Refresh(); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent &) { m_hover = m_pressed = false; Refresh(); });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent &) { m_pressed = true; SetFocus(); });
        Bind(wxEVT_LEFT_UP, [this](wxMouseEvent &) {
            if (!m_pressed) return;
            m_pressed = false;
            m_click();
        });
        Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent &event) { Refresh(); event.Skip(); });
        Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent &event) { Refresh(); event.Skip(); });
        Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent &event) {
            if (event.GetKeyCode() == WXK_SPACE || event.GetKeyCode() == WXK_RETURN)
                m_click();
            else if (event.GetKeyCode() == WXK_TAB)
                HandleAsNavigationKey(event);
            else
                event.Skip();
        });
    }

    void set(bool selected, Status status, const wxString &text)
    {
        if (selected == m_selected && status == m_status && text == m_text) return;
        m_selected = selected;
        m_status   = status;
        m_text     = text;
        Refresh();
    }

private:
    wxString              m_name, m_text;
    std::function<void()> m_click;
    Status                m_status   = Status::Checking;
    bool                  m_selected = false, m_hover = false, m_pressed = false;

    void paint()
    {
        const bool dark  = wxGetApp().dark_mode();
        auto       theme = [dark](const wxColour &color) { return dark ? StateColor::darkModeColorFor(color) : color; };
        wxAutoBufferedPaintDC dc(this);
        dc.SetBackground(wxBrush(GetParent()->GetBackgroundColour()));
        dc.Clear();
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        const wxSize   size   = GetClientSize();
        const double   border = FromDIP(m_selected ? 2 : 1), pad = FromDIP(10);
        const wxColour edge   = m_selected || HasFocus() ? ThemeColor::BrandGreen : m_hover ? ThemeColor::Grey500 : ThemeColor::Grey400;
        gc->SetPen(wxPen(theme(edge), int(border)));
        gc->SetBrush(wxBrush(theme(m_selected ? ThemeColor::LightGreen : m_hover ? ThemeColor::Grey200 : ThemeColor::White)));
        gc->DrawRoundedRectangle(border / 2, border / 2, size.x - border - 1, size.y - border - 1, FromDIP(8));

        double width, name_height, text_height;
        const bool usable = m_status != Status::Unavailable;
        gc->SetFont(GetFont().Bold(), theme(usable ? ThemeColor::TextPrimary : ThemeColor::TextDisabled));
        gc->GetTextExtent(m_name, &width, &name_height);
        const wxFont status_font = GetFont().Smaller();
        gc->SetFont(status_font, theme(ThemeColor::TextMuted));
        gc->GetTextExtent(m_text, &width, &text_height);
        const double top = (size.y - name_height - text_height - FromDIP(2)) / 2, dot = FromDIP(7);
        const double line = top + name_height + FromDIP(2);
        gc->DrawText(m_text, pad + dot + FromDIP(5), line);
        gc->SetFont(GetFont().Bold(), theme(usable ? ThemeColor::TextPrimary : ThemeColor::TextDisabled));
        gc->DrawText(m_name, pad, top);
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->SetBrush(wxBrush(theme(m_status == Status::Ready ? ThemeColor::BrandGreen : m_status == Status::Checking ? ThemeColor::Grey500 : ThemeColor::Warning)));
        gc->DrawEllipse(pad, line + (text_height - dot) / 2, dot, dot);
    }
};

}} // namespace Slic3r::GUI
