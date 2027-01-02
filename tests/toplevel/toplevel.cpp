///////////////////////////////////////////////////////////////////////////////
// Name:        tests/toplevel/toplevel.cpp
// Purpose:     Tests for wxTopLevelWindow
// Author:      Kevin Ollivier
// Created:     2008-05-25
// Copyright:   (c) 2009 Kevin Ollivier <kevino@theolliviers.com>
///////////////////////////////////////////////////////////////////////////////

// ----------------------------------------------------------------------------
// headers
// ----------------------------------------------------------------------------

#include "testprec.h"


#ifndef WX_PRECOMP
    #include "wx/app.h"
    #include "wx/dialog.h"
    #include "wx/frame.h"
    #include "wx/textctrl.h"
    #include "wx/toplevel.h"
#endif // WX_PRECOMP

#include "testableframe.h"
#include "waitfor.h"

#include "wx/uiaction.h"

class DestroyOnScopeExit
{
public:
    explicit DestroyOnScopeExit(wxTopLevelWindow* tlw)
        : m_tlw(tlw)
    {
    }

    ~DestroyOnScopeExit()
    {
        m_tlw->Destroy();
    }

private:
    wxTopLevelWindow* const m_tlw;

    wxDECLARE_NO_COPY_CLASS(DestroyOnScopeExit);
};

static void TopLevelWindowShowTest(wxTopLevelWindow* tlw)
{
    CHECK(!tlw->IsShown());

    wxTextCtrl* textCtrl = new wxTextCtrl(tlw, -1, "test");
    textCtrl->SetFocus();

// only run this test on platforms where ShowWithoutActivating is implemented.
#if defined(__WXMSW__) || defined(__WXMAC__)
    wxTheApp->GetTopWindow()->SetFocus();
    tlw->ShowWithoutActivating();
    CHECK(tlw->IsShown());
    CHECK(!tlw->IsActive());

    tlw->Hide();
    CHECK(!tlw->IsShown());
    CHECK(!tlw->IsActive());
#endif

    // Note that at least under MSW, ShowWithoutActivating() still generates
    // wxActivateEvent, so we must only start counting these events after the
    // end of the tests above.
    EventCounter countActivate(tlw, wxEVT_ACTIVATE);

    tlw->Show(true);
    countActivate.WaitEvent();

    // TLWs never become active when running under Xvfb, presumably because
    // there is no WM there.
    if ( !IsRunningUnderXVFB() )
        CHECK(tlw->IsActive());

    CHECK(tlw->IsShown());

    tlw->Hide();
    CHECK(!tlw->IsShown());

    countActivate.WaitEvent();
    CHECK(!tlw->IsActive());
}

TEST_CASE("wxTopLevel::Show", "[tlw][show]")
{
    SECTION("Dialog")
    {
        wxDialog* dialog = new wxDialog(nullptr, -1, "Dialog Test");
        DestroyOnScopeExit destroy(dialog);

        TopLevelWindowShowTest(dialog);
    }

    SECTION("Frame")
    {
        wxFrame* frame = new wxFrame(nullptr, -1, "Frame test");
        DestroyOnScopeExit destroy(frame);

        TopLevelWindowShowTest(frame);
    }
}

// Check that we receive the expected event when showing the TLW.
TEST_CASE("wxTopLevel::ShowEvent", "[tlw][show][event]")
{
    wxFrame* const frame = new wxFrame(nullptr, wxID_ANY, "Maximized frame");
    DestroyOnScopeExit destroy(frame);

    EventCounter countShow(frame, wxEVT_SHOW);

    frame->Maximize();
    frame->Show();

    CHECK( countShow.WaitEvent() );
}

#if wxUSE_UIACTIONSIMULATOR

// Check that moving the mouse doesn't change the cursor set for the window.
TEST_CASE("wxTopLevel::SetCursor", "[tlw][cursor]")
{
    if ( !EnableUITests() )
        return;

    wxFrame* const frame = new wxFrame(nullptr, wxID_ANY, "Cursor test",
                                       wxDefaultPosition, wxSize(300, 200));
    DestroyOnScopeExit destroy(frame);

    EventCounter countShow(frame, wxEVT_SHOW);
    frame->Show();
    countShow.WaitEvent();

    const wxCursor cursor(wxCURSOR_CROSS);
    frame->SetCursor(cursor);

    wxUIActionSimulator sim;
    EventCounter countMotion(frame, wxEVT_MOTION);
    const auto moveTo = [&](int x, int y)
    {
        countMotion.Clear();
        sim.MouseMove(frame->ClientToScreen(wxPoint(x, y)));

        // Don't use WaitEvent() here, as there can be more than one event.
        return WaitFor("mouse motion",
                       [&]() { return countMotion.GetCount() > 0; });
    };

    SECTION("Without wxEVT_SET_CURSOR handler")
    {
        REQUIRE( moveTo(50, 50) );
        CHECK( frame->GetCursor().IsSameAs(cursor) );

        REQUIRE( moveTo(60, 60) );
        CHECK( frame->GetCursor().IsSameAs(cursor) );
    }

    SECTION("With wxEVT_SET_CURSOR handler")
    {
        bool cursorSetByHandler = false;
        frame->Bind(wxEVT_SET_CURSOR, [&](wxSetCursorEvent& event)
            {
                cursorSetByHandler = event.GetX() < 100;
                if ( cursorSetByHandler )
                    event.SetCursor(wxCursor(wxCURSOR_SIZEWE));
                else
                    event.Skip();
            });

        REQUIRE( moveTo(50, 50) );
        CHECK( cursorSetByHandler );
        CHECK( frame->GetCursor().IsSameAs(cursor) );

        REQUIRE( moveTo(150, 50) );
        CHECK( !cursorSetByHandler );
        CHECK( frame->GetCursor().IsSameAs(cursor) );
    }
}

#endif // wxUSE_UIACTIONSIMULATOR
