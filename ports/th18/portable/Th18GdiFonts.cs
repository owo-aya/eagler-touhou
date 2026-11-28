using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;

// TH18 4704c0 / 470a40 use a transparent 16-bit RGB444 DIB, including the
// otherwise unused high nibble which tells the game which pixels GDI touched.
public static class Th18GdiFonts {
    [StructLayout(LayoutKind.Sequential)] struct Size { public int Width, Height; }
    [StructLayout(LayoutKind.Sequential)] struct Metrics {
        public int Height, Ascent, Descent, InternalLeading, ExternalLeading, Average, Maximum, Weight, Overhang, AspectX, AspectY;
        public ushort First, Last, Default, Break;
        public byte Italic, Underline, Strike, Pitch, Charset;
    }
    delegate int EnumFont(IntPtr logFont, IntPtr metric, uint type, IntPtr parameter);
    [DllImport("gdi32")] static extern IntPtr CreateCompatibleDC(IntPtr dc);
    [DllImport("gdi32")] static extern bool DeleteDC(IntPtr dc);
    [DllImport("gdi32")] static extern bool DeleteObject(IntPtr obj);
    [DllImport("gdi32")] static extern IntPtr SelectObject(IntPtr dc, IntPtr obj);
    [DllImport("gdi32")] static extern IntPtr CreateDIBSection(IntPtr dc, [In] int[] info, uint usage, out IntPtr pixels, IntPtr file, uint offset);
    [DllImport("gdi32", CharSet=CharSet.Unicode)] static extern IntPtr CreateFontW(int height, int width, int escape, int orientation, int weight, uint italic, uint underline, uint strike, uint charset, uint precision, uint clip, uint quality, uint family, string name);
    [DllImport("gdi32", CharSet=CharSet.Unicode)] static extern int GetTextFaceW(IntPtr dc, int count, StringBuilder name);
    [DllImport("gdi32")] static extern int EnumFontFamiliesExW(IntPtr dc, byte[] filter, EnumFont callback, IntPtr parameter, uint flags);
    [DllImport("gdi32")] static extern bool GetTextMetricsW(IntPtr dc, out Metrics metric);
    [DllImport("gdi32")] static extern int SetBkMode(IntPtr dc, int mode);
    [DllImport("gdi32")] static extern uint SetTextColor(IntPtr dc, uint color);
    [DllImport("gdi32")] static extern bool TextOutW(IntPtr dc, int x, int y, ref ushort character, int count);
    [DllImport("gdi32")] static extern bool GetTextExtentPoint32W(IntPtr dc, ref ushort character, int count, out Size size);
    [DllImport("gdi32")] static extern bool GdiFlush();

    sealed class Dib : IDisposable {
        internal readonly IntPtr Dc;
        internal readonly int Width, Height, Origin;
        internal readonly short[] Pixels;
        readonly short[] fill;
        readonly IntPtr pixels;
        int fillColor = -1;
        readonly IntPtr bitmap, oldBitmap, oldFont;
        internal Dib(IntPtr font, Metrics metrics) {
            // Linked CP932 private-use characters can overhang by more than 16 px in a 64 px face.
            Origin = metrics.Height;
            Width = (metrics.Maximum + 2*Origin + 1) & ~1;
            Height = metrics.Height + 2*Origin;
            Dc = CreateCompatibleDC(IntPtr.Zero);
            int[] info = new int[27];
            info[0]=108; info[1]=Width; info[2]=-Height; info[3]=(16<<16)|1; info[4]=3;
            info[10]=0xf00; info[11]=0xf0; info[12]=0xf; info[13]=0xf000;
            bitmap = CreateDIBSection(Dc, info, 0, out pixels, IntPtr.Zero, 0);
            Pixels = new short[Width * Height];
            fill = new short[Width * Height];
            oldBitmap=SelectObject(Dc,bitmap); oldFont=SelectObject(Dc,font);
            SetBkMode(Dc,1);
        }
        internal void Draw(ushort character, uint color, ushort background) {
            if (fillColor != background) {
                for (int i=0; i<fill.Length; ++i) fill[i]=unchecked((short)background);
                fillColor=background;
            }
            Marshal.Copy(fill,0,pixels,fill.Length);
            SetTextColor(Dc,color);
            TextOutW(Dc,Origin,Origin,ref character,1);
            GdiFlush();
            Marshal.Copy(pixels,Pixels,0,Pixels.Length);
        }
        public void Dispose() {
            SelectObject(Dc,oldFont); SelectObject(Dc,oldBitmap); DeleteObject(bitmap); DeleteDC(Dc);
        }
    }

    sealed class Face : IDisposable {
        internal readonly IntPtr Font;
        internal readonly string Name;
        internal readonly int Height, Weight;
        internal readonly Dib Light, Dark;
        internal readonly List<Entry> Entries = new List<Entry>();
        internal Face(int height, int weight, string name, uint family) {
            Font = CreateFontW(height,0,0,0,weight,0,0,0,128,0,0,2,family,name);
            IntPtr dc = CreateCompatibleDC(IntPtr.Zero);
            IntPtr old = SelectObject(dc,Font);
            Metrics tm; GetTextMetricsW(dc,out tm);
            var selected = new StringBuilder(32);
            GetTextFaceW(dc,selected.Capacity,selected);
            Name=selected.ToString(); Height=tm.Height; Weight=tm.Weight;
            SelectObject(dc,old); DeleteDC(dc);
            Light=new Dib(Font,tm);
            Dark=new Dib(Font,tm);
        }
        public void Dispose() { Light.Dispose(); Dark.Dispose(); DeleteObject(Font); }
    }

    struct Entry {
        internal uint Offset;
        internal ushort Bytes, Width, Height;
        internal short Advance, Left, Top;
        internal void Write(BinaryWriter w) {
            w.Write(Offset); w.Write(Bytes); w.Write(Advance); w.Write(Left); w.Write(Top); w.Write(Width); w.Write(Height);
        }
    }
    struct Sample { internal Face Face; internal ushort Code; internal int Pixel, Shift; }

    static bool HasMeiryo() {
        IntPtr dc=CreateCompatibleDC(IntPtr.Zero);
        byte[] logFont=new byte[92];
        logFont[23]=1;
        Encoding.Unicode.GetBytes("メイリオ").CopyTo(logFont,28);
        bool found=false;
        EnumFontFamiliesExW(dc,logFont,delegate {found=true; return 0;},IntPtr.Zero,0);
        DeleteDC(dc); return found;
    }

    static Entry Capture(Face face, ushort code, Stream output, byte[] classIds, List<Sample> samples) {
        Size size;
        GetTextExtentPoint32W(face.Light.Dc,ref code,1,out size);
        face.Light.Draw(code,0xffffff,0xf000);
        face.Dark.Draw(code,0,0xffff);
        int width=face.Light.Width, height=face.Light.Height;
        int left=width, top=height, right=0, bottom=0;
        for (int y=0; y<height; ++y) {
            for (int x=0; x<width; ++x) {
                if ((ushort)face.Light.Pixels[y*width+x]>=0x1000) continue;
                if (x<left) left=x;
                if (x>=right) right=x+1;
                if (y<top) top=y;
                bottom=y+1;
            }
        }
        var e=new Entry {Offset=(uint)output.Position, Advance=(short)size.Width};
        if (right==0) return e;
        e.Left=(short)(left-face.Light.Origin); e.Top=(short)(top-face.Light.Origin);
        e.Width=(ushort)(right-left); e.Height=(ushort)(bottom-top);

        byte[] pixels=new byte[e.Width*e.Height*3];
        for (int y=top; y<bottom; ++y) for (int x=left; x<right; ++x) {
            int p=y*width+x, light=(ushort)face.Light.Pixels[p], dark=(ushort)face.Dark.Pixels[p];
            if (light>=0x1000) continue;
            for (int c=0; c<3; ++c) {
                int shift=8-4*c, key=(((light>>shift)&15)<<4)|((dark>>shift)&15);
                if (classIds[key]==0) {
                    samples.Add(new Sample {Face=face, Code=code, Pixel=p, Shift=shift});
                    classIds[key]=checked((byte)samples.Count);
                }
                pixels[((y-top)*e.Width+x-left)*3+c]=classIds[key];
            }
        }
        using (var compressed=new DeflateStream(output,CompressionLevel.Optimal,true))
            compressed.Write(pixels,0,pixels.Length);
        e.Bytes=checked((ushort)(output.Position-e.Offset));
        return e;
    }

    public static void Write(string filename, string stylesHeader, string cp932Header) {
        var chars = new SortedSet<ushort>();
        foreach (Match m in Regex.Matches(File.ReadAllText(cp932Header),@"0x([0-9a-fA-F]{4})"))
            chars.Add(Convert.ToUInt16(m.Groups[1].Value,16));
        chars.Add(0xfffd);
        var faces = new List<Face>();
        var slots = new List<byte>();
        bool meiryo=HasMeiryo();
        try {
            const string pattern=@"\{\s*(\d+),\s*(\d+),\s*(true|false),\s*(\d+),\s*(\d+)\s*\}";
            foreach (Match m in Regex.Matches(File.ReadAllText(stylesHeader),pattern)) {
                bool mincho=m.Groups[3].Value=="true", useMeiryo=meiryo && !mincho;
                int height=int.Parse(m.Groups[meiryo?2:1].Value), weight=int.Parse(m.Groups[meiryo?5:4].Value);
                var face=new Face(height,weight,useMeiryo?"メイリオ":mincho?"ＭＳ 明朝":"ＭＳ ゴシック",useMeiryo?1u:17u);
                int id=faces.FindIndex(f=>f.Name==face.Name && f.Height==face.Height && f.Weight==face.Weight);
                if (id<0) {id=faces.Count; faces.Add(face);} else face.Dispose();
                slots.Add((byte)id);
            }
            using (var stream=File.Create(filename))
            using (var w=new BinaryWriter(stream)) {
                w.Write(0u);
                var samples=new List<Sample>();
                var ids=new byte[256];
                foreach (Face f in faces) {
                    foreach (ushort code in chars) f.Entries.Add(Capture(f,code,stream,ids,samples));
                    Console.WriteLine("{0}, {1}px, weight {2}", f.Name, f.Height, f.Weight);
                }
                uint index=(uint)stream.Position;
                w.Write((byte)(meiryo?1:0)); w.Write((byte)faces.Count); w.Write(slots.ToArray());
                w.Write((ushort)chars.Count); w.Write((ushort)(samples.Count+1));
                foreach (ushort c in chars) w.Write(c);
                foreach (Face f in faces) foreach (Entry e in f.Entries) e.Write(w);
                w.Write(new byte[4096]); // class zero is outside the painted glyph.
                foreach (Sample sample in samples) {
                    byte[] blend=new byte[4096];
                    for (int bg=0; bg<16; ++bg) for (int fg=0; fg<256; ++fg) {
                        sample.Face.Light.Draw(sample.Code,(uint)(fg*0x10101),(ushort)(0xf000|bg*0x111));
                        blend[bg*256+fg]=(byte)((sample.Face.Light.Pixels[sample.Pixel]>>sample.Shift)&15);
                    }
                    w.Write(blend);
                }
                stream.Position=0;
                w.Write(index);
            }
        } finally {
            foreach (Face f in faces) f.Dispose();
        }
    }
}
