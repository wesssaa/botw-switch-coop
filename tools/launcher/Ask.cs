using System.Runtime.InteropServices;

namespace BotwCoopLauncher;

/// <summary>
/// Een vraag met Ja en Nee in de taal van de launcher. MessageBox neemt de knoppen in de taal van Windows, en dan staat er bij een
/// Engelse launcher « Yes = … » boven een knop « Ja ».
/// </summary>
static class Ask
{
    public static TaskDialogButton Cancel => new(L.T("Annuleren", "Cancel"));

    /// <param name="no">Nee is de knop die al gekozen is (Enter).</param>
    /// <param name="cancel">Ook een knop Annuleren.</param>
    /// <param name="onTop">Boven alles, ook boven Ryujinx (zonder eigenaar).</param>
    public static DialogResult Show(IWin32Window owner, string text, string caption, MessageBoxIcon icon, bool no = false, bool cancel = false, bool onTop = false)
    {
        var (page, yes, not) = Build(text, caption, icon, no, cancel);
        if (onTop)
            page.Created += (_, _) => SetWindowPos(page.BoundDialog.Handle, new IntPtr(-1), 0, 0, 0, 0, 0x3);   // boven, zelfde plek en maat
        var answer = owner == null ? TaskDialog.ShowDialog(page) : TaskDialog.ShowDialog(owner, page);
        return answer == yes ? DialogResult.Yes : answer == not ? DialogResult.No : DialogResult.Cancel;
    }

    internal static (TaskDialogPage Page, TaskDialogButton Yes, TaskDialogButton No) Build(string text, string caption, MessageBoxIcon icon, bool no, bool cancel)
    {
        TaskDialogButton yes = new(L.T("Ja", "Yes")), not = new(L.T("Nee", "No"));
        var page = new TaskDialogPage
        {
            Caption = caption, Text = text, Icon = icon == MessageBoxIcon.Warning ? TaskDialogIcon.Warning : TaskDialogIcon.Information,
            Buttons = { yes, not }, DefaultButton = no ? not : yes, AllowCancel = cancel, SizeToContent = true,
        };
        if (cancel)
            page.Buttons.Add(Cancel);
        return (page, yes, not);
    }

    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int width, int height, uint flags);
}
