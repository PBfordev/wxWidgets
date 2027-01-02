/////////////////////////////////////////////////////////////////////////////
// Name:        src/qt/filedlg.cpp
// Author:      Sean D'Epagnier
// Copyright:   (c) 2014 Sean D'Epagnier
// Licence:     wxWindows licence
/////////////////////////////////////////////////////////////////////////////

// For compilers that support precompilation, includes "wx.h".
#include "wx/wxprec.h"

// This implementation is not used under Windows where wxMSW one is.
#if wxUSE_FILEDLG && !defined(__WINDOWS__)

#include "wx/filename.h"

#include "wx/qt/private/converter.h"
#include "wx/qt/private/winevent.h"
#include "wx/filedlg.h"
#include "wx/dirdlg.h"

#include <QtWidgets/QFileDialog>
#include <QtWidgets/QLineEdit>

class wxQtFileDialog : public wxQtEventSignalHandler< QFileDialog, wxDialog >
{
public:
    wxQtFileDialog( wxWindow *parent, wxDialog *handler,
                    const wxString& message, const wxString& defaultDir,
                    const wxString& defaultFile, const wxString& wildCard, long style )
        : wxQtEventSignalHandler<QFileDialog,wxDialog>(parent, handler)
    {
        setLabelText(QFileDialog::LookIn, wxQtConvertString(message));
        setDirectory(wxQtConvertString(defaultDir));
        selectFile(wxQtConvertString(defaultFile));

        SetWildcard(wildCard);

        if (style & wxFD_FILE_MUST_EXIST)
            setFileMode(ExistingFile);
        else if (style & wxFD_MULTIPLE)
            setFileMode(ExistingFiles);

        if (style & wxFD_SAVE)
            setAcceptMode(AcceptSave);

        if (style & wxFD_CHANGE_DIR)
            connect(this, &QDialog::accepted, this, &wxQtFileDialog::changeDirectory);
    }

    void SetWildcard(const wxString& wildCard)
    {
        QStringList filters;

        // Don't set any filters at all if there is no wildcard.
        if (!wildCard.empty())
        {
            wxArrayString descriptions, patterns;
            const int count = wxParseCommonDialogsFilter(wildCard, descriptions, patterns);
            for (int i = 0; i < count; i++)
            {
                QString name = wxQtConvertString(descriptions[i]).trimmed();
                QString filter = wxQtConvertString(patterns[i]);

                // Qt needs the patterns in parentheses at the end, so discard
                // them if they are already there, but keep any other text, as
                // it can be the only difference between two descriptions.
                const auto pos = name.lastIndexOf("(");
                if (pos != -1 && name.endsWith(")"))
                {
                    const QString last = name.mid(pos + 1, name.length() - pos - 2);
                    if (last.contains("*") || last == filter)
                        name = name.left(pos).trimmed();
                }

                // replace filter ; separator with qt style space
                filter.replace(";", " ");

                filters += name + " (" + filter + ")";
            }
        }

        ChangeFilters([&]() { setNameFilters(filters); });
    }

    void SelectFilter(const QString& filter)
    {
        ChangeFilters([&]() { selectNameFilter(filter); });
    }

    // Return true if the filters were changed since showing the dialog.
    bool IsFilterPending() const { return m_filterPending; }

    virtual void setVisible(bool visible) override
    {
        wxQtEventSignalHandler<QFileDialog, wxDialog>::setVisible(visible);

        if (visible)
            m_filterPending = false;
    }

    void changeDirectory()
    {
        wxSetWorkingDirectory(wxQtConvertString(directory().absolutePath()));
    }

private:
    template <typename Func>
    void ChangeFilters(Func func)
    {
        // Selecting a filter replaces the extension of the file name in Qt's
        // own save dialog, but this should be only done when the user does it,
        // so restore the name. There is no such control in the native dialogs.
        QLineEdit* const edit = findChild<QLineEdit*>("fileNameEdit");
        const QString name = edit ? edit->text() : QString();

        func();

        if (edit && edit->text() != name)
            edit->setText(name);

        m_filterPending = !isVisible();
    }

    bool m_filterPending = true;
};

wxIMPLEMENT_DYNAMIC_CLASS(wxFileDialog, wxDialog);

wxFileDialog::wxFileDialog(wxWindow *parent,
                           const wxString& message,
                           const wxString& defaultDir,
                           const wxString& defaultFile,
                           const wxString& wildCard,
                           long style,
                           const wxPoint& pos,
                           const wxSize& sz,
                           const wxString& name)
{
    Create(parent, message, defaultDir, defaultFile,
           wildCard, style, pos, sz, name);
}

bool wxFileDialog::Create(wxWindow *parent,
                          const wxString& message,
                          const wxString& defaultDir,
                          const wxString& defaultFile,
                          const wxString& wildCard,
                          long style,
                          const wxPoint& pos,
                          const wxSize& sz,
                          const wxString& name)
{
    if ( !wxFileDialogBase::Create(parent, message, defaultDir, defaultFile,
                                   wildCard, style, pos, sz, name) )
        return false;

    // Use m_wildCard, which always has a description, unlike wildCard itself.
    m_qtWindow = new wxQtFileDialog( parent, this, message, defaultDir,
                                     defaultFile, m_wildCard, style);

    return wxTopLevelWindow::Create( parent, wxID_ANY, message, pos, sz, style, name );
}

wxString wxFileDialog::GetPath() const
{
    wxCHECK_MSG( !HasFlag(wxFD_MULTIPLE), wxString(), "When using wxFD_MULTIPLE, must call GetPaths() instead" );

    wxArrayString paths;
    GetPaths(paths);
    if (paths.empty())
        return "";

    return paths[0];
}

void wxFileDialog::GetPaths(wxArrayString& paths) const
{
    QStringList selectedfiles = GetQFileDialog()->selectedFiles();
    foreach (QString file, selectedfiles)
        paths.Add(wxQtConvertString(file));
}

wxString wxFileDialog::GetFilename() const
{
    wxCHECK_MSG( !HasFlag(wxFD_MULTIPLE), wxString(), "When using wxFD_MULTIPLE, must call GetFilenames() instead" );

    wxArrayString filenames;
    GetFilenames(filenames);
    if ( filenames.empty() )
        return "";

    return filenames[0];
}

void wxFileDialog::GetFilenames(wxArrayString& files) const
{
    QStringList selectedfiles = GetQFileDialog()->selectedFiles();
    foreach (QString file, selectedfiles )
    {
        wxFileName fn = wxQtConvertString(file);
        files.Add(fn.GetFullName());
    }
}

int wxFileDialog::GetFilterIndex() const
{
    const wxQtFileDialog* const
        dialog = static_cast<const wxQtFileDialog*>(GetQFileDialog());

    // Until they are shown, native dialogs may not know the selected filter or
    // still return the one selected when they were shown the last time.
    if (dialog->IsFilterPending())
        return m_filterIndex;

    const int index = static_cast<int>(
        dialog->nameFilters().indexOf(dialog->selectedNameFilter())
    );

    // Some native dialogs may not know the selected filter at all.
    return index == -1 ? m_filterIndex : index;
}

void wxFileDialog::SetMessage(const wxString& message)
{
    wxFileDialogBase::SetMessage(message);

    GetQFileDialog()->setLabelText(QFileDialog::LookIn, wxQtConvertString(message));
}

void wxFileDialog::SetPath(const wxString& path)
{
    GetQFileDialog()->selectFile(wxQtConvertString(path));
}

void wxFileDialog::SetDirectory(const wxString& dir)
{
    wxFileDialogBase::SetDirectory(dir);

    GetQFileDialog()->setDirectory(wxQtConvertString(dir));
}

void wxFileDialog::SetFilename(const wxString& name)
{
    SetPath(name);
}

void wxFileDialog::SetWildcard(const wxString& wildCard)
{
    wxFileDialogBase::SetWildcard(wildCard);

    // Use the default wildcard instead of the empty one, as QFileDialog could
    // continue using the old filter if we just removed all of them.
    static_cast<wxQtFileDialog*>(GetQFileDialog())->SetWildcard(
        wildCard.empty() ? wxString::Format(_("All files (%s)|%s"),
                                            wxFileSelectorDefaultWildcardStr,
                                            wxFileSelectorDefaultWildcardStr)
                         : wildCard
    );

    // The old index doesn't make sense for the new filters.
    SetFilterIndex(0);
}

void wxFileDialog::SetFilterIndex(int filterIndex)
{
    QStringList filters = GetQFileDialog()->nameFilters();
    if (filterIndex < 0 || filterIndex >= filters.size())
        return;

    m_filterIndex = filterIndex;
    static_cast<wxQtFileDialog*>(GetQFileDialog())->SelectFilter(filters.at(filterIndex));
}

QFileDialog *wxFileDialog::GetQFileDialog() const
{
    return static_cast<QFileDialog *>(m_qtWindow);
}

// Qt implements File and Dir Dialogs in the same class, so use a derived
// helper class to save duplication
class wxQtDirDialog : public wxQtFileDialog
{
public:
    wxQtDirDialog(wxWindow *parent,
                  wxDialog *handler,
                  const wxString& message,
                  const wxString& defaultPath,
                  long style )

        : wxQtFileDialog( parent, handler, message, defaultPath, "", "",
                          (style & wxDD_DIR_MUST_EXIST ? wxFD_FILE_MUST_EXIST : 0) |
                          (style & wxDD_CHANGE_DIR ? wxFD_CHANGE_DIR : 0 ))
        {
            setFileMode(QFileDialog::Directory);
            setOption(ShowDirsOnly, true);
        }
};

wxIMPLEMENT_DYNAMIC_CLASS(wxDirDialog, wxDialog);

wxDirDialog::wxDirDialog(wxWindow *parent,
                         const wxString& message,
                         const wxString& defaultPath,
                         long style,
                         const wxPoint& pos,
                         const wxSize& size,
                         const wxString& name)
{
    Create(parent, message, defaultPath, style, pos, size, name);
}

bool wxDirDialog::Create(wxWindow *parent,
                         const wxString& message,
                         const wxString& defaultPath,
                         long style,
                         const wxPoint& pos,
                         const wxSize& size,
                         const wxString& name)
{
    m_qtWindow = new wxQtDirDialog( parent, this, message, defaultPath, style);
    return wxTopLevelWindow::Create( parent, wxID_ANY, message, pos, size, style, name );
}

wxString wxDirDialog::GetPath() const
{
    QStringList selectedfiles = GetQFileDialog()->selectedFiles();
    if (selectedfiles.size() > 0)
        return wxQtConvertString(selectedfiles.first());

    return "";
}

void wxDirDialog::SetPath(const wxString& path)
{
    GetQFileDialog()->selectFile(wxQtConvertString(path));
}

QFileDialog *wxDirDialog::GetQFileDialog() const
{
    return static_cast<QFileDialog *>(m_qtWindow);
}

#endif // wxUSE_FILEDLG  && !defined(__WINDOWS__)
