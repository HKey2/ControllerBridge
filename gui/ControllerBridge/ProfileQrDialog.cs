namespace ControllerBridge;

internal sealed class ProfileQrDialog : Form
{
    private readonly PictureBox preview = new() { Dock = DockStyle.Fill, SizeMode = PictureBoxSizeMode.Zoom, BackColor = Ui.Surface, Margin = new(8) };
    private readonly Label status = Ui.Label("", 10);
    private readonly Action? copyImage;
    private readonly Action? pasteImage;
    internal DeviceProfile? ImportedProfile { get; private set; }

    internal ProfileQrDialog(DeviceProfile? export = null)
    {
        using IDisposable layout = Ui.Form(this, export is null ? L.T("QRインポート", "QR Import") : L.T("QRエクスポート", "QR Export"), new(620, 760), new(520, 560));
        MinimizeBox = MaximizeBox = false;
        TableLayoutPanel root = new() { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 3, Padding = new(12) };
        root.ColumnStyles.Add(new(SizeType.Percent, 100));
        root.RowStyles.Add(new(SizeType.Percent, 100)); root.RowStyles.Add(new(SizeType.AutoSize)); root.RowStyles.Add(new(SizeType.AutoSize));
        status.Dock = DockStyle.Fill; status.MaximumSize = new(560, 0); status.Margin = new(8);
        FlowLayoutPanel buttons = new() { Dock = DockStyle.Fill, AutoSize = true, WrapContents = true };
        root.Controls.Add(preview, 0, 0); root.Controls.Add(status, 0, 1); root.Controls.Add(buttons, 0, 2);
        Controls.Add(root);
        Button close = Ui.Button(L.T("閉じる", "Close"), (_, _) => Close());
        close.DialogResult = DialogResult.Cancel; CancelButton = close;
        if (export is not null)
        {
            DeviceProfile copy = export.Clone();
            preview.Image = ProfileQr.Render(copy);
            status.Text = L.T("この画像にプロファイル1件の設定が含まれています。", "This image contains the settings for one profile.");
            buttons.Controls.Add(Ui.Button(L.T("PNG保存", "Save PNG"), (_, _) => Run(() =>
            {
                using SaveFileDialog dialog = new() { Filter = "PNG (*.png)|*.png", DefaultExt = "png", AddExtension = true,
                    OverwritePrompt = true, FileName = ProfileQr.FileName(copy), Title = L.T("QR画像を保存", "Save QR image") };
                if (dialog.ShowDialog(this) != DialogResult.OK) return;
                ProfileQr.Save(dialog.FileName, (Bitmap)preview.Image!, copy);
                status.Text = L.T("QR画像を保存しました。", "Saved the QR image.");
            }), primary: true));
            copyImage = () => Run(() =>
            {
                Clipboard.SetImage(preview.Image!);
                status.Text = L.T("QR画像をコピーしました。", "Copied the QR image.");
            });
            buttons.Controls.Add(Ui.Button(L.T("画像をコピー", "Copy image"), (_, _) => copyImage()));
        }
        else
        {
            status.Text = L.T("QR画像を開くか、コピーした画像を貼り付けてください。", "Open a QR image or paste a copied image.");
            Button import = Ui.Button(L.T("インポート", "Import"), (_, _) => { DialogResult = DialogResult.OK; Close(); }, primary: true);
            import.Enabled = false; AcceptButton = import;
            void ReadImage(Image image)
            {
                // Clear the previous candidate before reading; a failed replacement must not import it.
                ImportedProfile = null; import.Enabled = false;
                Image? previous = preview.Image; preview.Image = image; previous?.Dispose();
                DeviceProfile profile = ProfileQr.ReadImage(image);
                ImportedProfile = profile; import.Enabled = true;
                status.Text = profile.Name + "\n" + L.T("未使用スロットの編集へ取り込みます。デバイスへの保存は後で行います。", "Import into the unused slot as a draft. Save to the device afterwards.");
            }
            void ResetCandidate()
            {
                ImportedProfile = null; import.Enabled = false;
                Image? previous = preview.Image; preview.Image = null; previous?.Dispose();
                status.Text = L.T("QR画像を開くか、コピーした画像を貼り付けてください。", "Open a QR image or paste a copied image.");
            }
            buttons.Controls.Add(Ui.Button(L.T("画像を開く", "Open image"), (_, _) => Run(() =>
            {
                using OpenFileDialog dialog = new() { Filter = L.T("画像 (*.png;*.jpg;*.jpeg;*.bmp;*.gif)|*.png;*.jpg;*.jpeg;*.bmp;*.gif", "Images (*.png;*.jpg;*.jpeg;*.bmp;*.gif)|*.png;*.jpg;*.jpeg;*.bmp;*.gif"), CheckFileExists = true };
                if (dialog.ShowDialog(this) != DialogResult.OK) return;
                ResetCandidate(); ReadImage(ProfileQr.LoadImage(dialog.FileName));
            })));
            pasteImage = () => Run(() =>
            {
                ResetCandidate();
                Image image = Clipboard.GetImage() ?? throw new InvalidDataException(L.T("クリップボードに画像がありません。", "The clipboard does not contain an image."));
                ReadImage(image);
            });
            buttons.Controls.Add(Ui.Button(L.T("画像を貼り付け", "Paste image"), (_, _) => pasteImage()));
            buttons.Controls.Add(import);
        }
        buttons.Controls.Add(close);
    }

    protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
    {
        if (keyData == (Keys.Control | Keys.C) && copyImage is not null) { copyImage(); return true; }
        if (keyData == (Keys.Control | Keys.V) && pasteImage is not null) { pasteImage(); return true; }
        return base.ProcessCmdKey(ref msg, keyData);
    }

    private void Run(Action action)
    {
        try { UseWaitCursor = true; action(); }
        catch (Exception ex) { Ui.Error(this, ex); }
        finally { UseWaitCursor = false; }
    }
    protected override void Dispose(bool disposing)
    {
        if (disposing) { preview.Image?.Dispose(); preview.Image = null; }
        base.Dispose(disposing);
    }
}
