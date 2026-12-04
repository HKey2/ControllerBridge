using System.Drawing.Imaging;
using System.Drawing.Drawing2D;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using ZXing;
using ZXing.Common;
using ZXing.QrCode;
using ErrorCorrectionLevel = ZXing.QrCode.Internal.ErrorCorrectionLevel;

namespace ControllerBridge;

internal static class ProfileQr
{
    // CBP1 fixes the envelope to a GUID and a v13 profile, followed by SHA-256.
    // Compress before Base64 so typical profiles remain easy to scan.
    private const string Prefix = "CBP1:";
    private const int ProfileBytes = 896, ContentBytes = 16 + ProfileBytes, EnvelopeBytes = ContentBytes + 32;
    private const int MaxTextLength = 2048;
    internal static string DisplayVersion
    {
        get
        {
            Version version = typeof(ProfileQr).Assembly.GetName().Version!;
            return "v" + version.ToString(3);
        }
    }

    internal static string Encode(DeviceProfile profile)
    {
        byte[] data = profile.Encode();
        if (!profile.Enabled || data.Length != ProfileBytes || Wire.U16(data, 0) != 13) throw Invalid();
        byte[] envelope = new byte[EnvelopeBytes];
        profile.ProfileId.ToByteArray().CopyTo(envelope, 0);
        data.CopyTo(envelope, 16);
        SHA256.HashData(envelope.AsSpan(0, ContentBytes), envelope.AsSpan(ContentBytes));
        using MemoryStream stream = new();
        using (ZLibStream compressed = new(stream, CompressionLevel.SmallestSize, leaveOpen: true)) compressed.Write(envelope);
        return Prefix + Convert.ToBase64String(stream.ToArray());
    }

    internal static DeviceProfile Decode(string text)
    {
        if (text.Length > MaxTextLength || !text.StartsWith(Prefix, StringComparison.Ordinal)) throw Invalid();
        try
        {
            using MemoryStream source = new(Convert.FromBase64String(text[Prefix.Length..]), writable: false);
            using ZLibStream compressed = new(source, CompressionMode.Decompress);
            byte[] envelope = new byte[EnvelopeBytes];
            compressed.ReadExactly(envelope);
            if (compressed.ReadByte() != -1 || !CryptographicOperations.FixedTimeEquals(
                SHA256.HashData(envelope.AsSpan(0, ContentBytes)), envelope.AsSpan(ContentBytes))) throw Invalid();
            byte[] data = envelope.AsSpan(16, ProfileBytes).ToArray();
            if (Wire.U16(data, 0) != 13) throw Invalid();
            DeviceProfile profile = DeviceProfile.Decode(data);
            if (!profile.Enabled) throw Invalid();
            profile.ProfileId = new Guid(envelope.AsSpan(0, 16));
            return profile;
        }
        catch (Exception ex) when (ex is System.FormatException or IOException or ArgumentException)
        {
            throw Invalid();
        }
    }

    internal static Bitmap Render(DeviceProfile profile)
    {
        const int size = 680, scale = 8, textHeight = 16;
        string payload = Encode(profile);
        BitMatrix? matrix = null;
        // Keep exact 8-pixel modules. Try less redundancy for larger profiles
        // rather than resampling or cropping, leaving space for the labels.
        foreach (ErrorCorrectionLevel correction in new[] { ErrorCorrectionLevel.Q, ErrorCorrectionLevel.M, ErrorCorrectionLevel.L })
        {
            BitMatrix candidate = new QRCodeWriter().encode(payload, BarcodeFormat.QR_CODE, 0, 0,
                new Dictionary<EncodeHintType, object> { [EncodeHintType.ERROR_CORRECTION] = correction, [EncodeHintType.MARGIN] = 4 });
            if (candidate.Width * scale <= size - 2 * textHeight) { matrix = candidate; break; }
        }
        if (matrix is null) throw new InvalidDataException(L.T(
            "このプロファイルは680×680pxのQR画像に収まりません。JSONエクスポートを使用してください。",
            "This profile does not fit in a 680×680 px QR image. Use JSON Export instead."));
        int side = matrix.Width * scale, origin = (size - side) / 2;
        Bitmap image = new(size, size, PixelFormat.Format24bppRgb);
        try
        {
            using Graphics g = Graphics.FromImage(image);
            g.Clear(Color.White);
            for (int y = 0; y < matrix.Height; y++)
                for (int x = 0; x < matrix.Width; x++)
                    if (matrix[x, y]) g.FillRectangle(Brushes.Black, origin + x * scale, origin + y * scale, scale, scale);
            float margin = origin + 4 * scale, labelHeight = margin * .9f - 8, inset = (margin - labelHeight) / 2;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            DrawLine(g, "Controller Bridge " + DisplayVersion, new(8, inset, size - 16, labelHeight), FontStyle.Bold);
            DrawLine(g, profile.Name, new(8, size - margin + inset, size - 16, labelHeight), FontStyle.Bold);
            return image;
        }
        catch { image.Dispose(); throw; }
    }

    private static void DrawLine(Graphics g, string text, RectangleF area, FontStyle style)
    {
        using Font font = new(L.FontFamily, 100, style, GraphicsUnit.Pixel);
        using GraphicsPath glyphs = new();
        glyphs.AddString(text, font.FontFamily, (int)style, font.Size, PointF.Empty, StringFormat.GenericTypographic);
        RectangleF bounds = glyphs.GetBounds();
        if (bounds.Width <= 0 || bounds.Height <= 0) return;
        float scale = Math.Min(area.Width / bounds.Width, area.Height / bounds.Height);
        using Matrix transform = new(scale, 0, 0, scale,
            area.X + (area.Width - bounds.Width * scale) / 2 - bounds.X * scale,
            area.Y + (area.Height - bounds.Height * scale) / 2 - bounds.Y * scale);
        glyphs.Transform(transform);
        g.FillPath(Brushes.Black, glyphs);
    }

    internal static Bitmap LoadImage(string path)
    {
        if (new FileInfo(path).Length > 32 * 1024 * 1024) throw ImageTooLarge();
        using Image image = Image.FromFile(path);
        ValidateImageSize(image);
        return new Bitmap(image);
    }

    private static void ValidateImageSize(Image image)
    {
        if (image.Width > 8192 || image.Height > 8192 || (long)image.Width * image.Height > 16_000_000) throw ImageTooLarge();
    }

    internal static DeviceProfile ReadImage(Image image)
    {
        ValidateImageSize(image);
        // Flatten transparency on white and make the pixel layout explicit, without an extra imaging dependency.
        using Bitmap bitmap = new(image.Width, image.Height, PixelFormat.Format32bppRgb);
        using (Graphics g = Graphics.FromImage(bitmap)) { g.Clear(Color.White); g.DrawImageUnscaled(image, 0, 0); }
        byte[] pixels = new byte[checked(bitmap.Width * bitmap.Height * 4)];
        BitmapData locked = bitmap.LockBits(new(0, 0, bitmap.Width, bitmap.Height), ImageLockMode.ReadOnly, PixelFormat.Format32bppRgb);
        try
        {
            for (int y = 0; y < bitmap.Height; y++) Marshal.Copy(locked.Scan0 + y * locked.Stride, pixels, y * bitmap.Width * 4, bitmap.Width * 4);
        }
        finally { bitmap.UnlockBits(locked); }
        BarcodeReaderGeneric reader = new() { AutoRotate = true, Options = new DecodingOptions
            { TryHarder = true, TryInverted = true, PossibleFormats = [BarcodeFormat.QR_CODE] } };
        Result[] results = reader.DecodeMultiple(pixels, bitmap.Width, bitmap.Height, RGBLuminanceSource.BitmapFormat.BGR32) ?? [];
        string[] profiles = results.Select(r => r.Text).Where(t => t is not null && t.StartsWith(Prefix, StringComparison.Ordinal)).Distinct().ToArray();
        if (profiles.Length > 1) throw new InvalidDataException(L.T("複数のプロファイルQRがあります。1つだけの画像を選んでください。", "The image contains multiple profile QR codes. Choose an image with just one."));
        if (profiles.Length == 0) throw new InvalidDataException(L.T("Controller BridgeのプロファイルQRを読み取れませんでした。鮮明な画像を選んでください。", "No Controller Bridge profile QR could be read. Choose a clear image."));
        return Decode(profiles[0]);
    }

    internal static void Save(string path, Bitmap image, DeviceProfile profile)
    {
        string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            image.Save(temporary, ImageFormat.Png);
            using Bitmap check = LoadImage(temporary);
            if (!ReadImage(check).SameContent(profile)) throw new IOException(L.T("QR画像の照合に失敗しました。", "The QR image could not be verified."));
            if (File.Exists(path)) File.Replace(temporary, path, null); else File.Move(temporary, path);
        }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
    }

    internal static string FileName(DeviceProfile profile)
    {
        string name = string.Concat(profile.Name.Select(c => Path.GetInvalidFileNameChars().Contains(c) ? '_' : c)).TrimEnd('.', ' ');
        return "ControllerBridge-" + name + "-QR.png";
    }
    private static InvalidDataException Invalid() => new(L.T("未対応または破損したプロファイルQRです。", "The profile QR is unsupported or damaged."));
    private static InvalidDataException ImageTooLarge() => new(L.T("QR画像が大きすぎます。画像を縮小してから読み込んでください。", "The QR image is too large. Reduce its dimensions before importing."));
}
