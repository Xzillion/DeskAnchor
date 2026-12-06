# Package the transparent master and a simplified, pixel-aligned tray mark.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;

public static class DeskAnchorIcon {
    static void Tile(Graphics g, string color, int x, int y, int w, int h, int radius) {
        int d = 2 * radius;
        using (var path = new GraphicsPath())
        using (var fill = new SolidBrush(ColorTranslator.FromHtml(color))) {
            path.AddArc(x,y,d,d,180,90); path.AddArc(x+w-d,y,d,d,270,90);
            path.AddArc(x+w-d,y+h-d,d,d,0,90); path.AddArc(x,y+h-d,d,d,90,90);
            path.CloseFigure(); g.FillPath(fill,path);
        }
    }
    static void Tray(Graphics g, int side) {
        g.SmoothingMode = SmoothingMode.AntiAlias;
        g.ScaleTransform(side/32f,side/32f);
        Tile(g,"#2479FF",1,8,6,19,3); Tile(g,"#2479FF",25,9,6,18,3);
        Tile(g,"#1459E7",1,14,30,16,4); Tile(g,"#103989",5,12,22,15,3);
        for(int row=0;row<2;row++)
            for(int col=0;col<(row==0?2:3);col++)
                Tile(g,"#EDF6FF",6+7*col,13+7*row,5,5,1);
        Tile(g,"#FFA51B",20,2,9,9,2);
    }
    public static void Build(string source, string destination) {
        int[] sizes = {16,20,24,32,40,48,64,96,128,256};
        using (var master = new Bitmap(source))
        using (var content = new MemoryStream())
        using (var output = new BinaryWriter(File.Create(destination))) {
            output.Write((ushort)0); output.Write((ushort)1); output.Write((ushort)sizes.Length);
            foreach (int size in sizes) {
                long offset = content.Position;
                using (var bitmap = new Bitmap(size,size,PixelFormat.Format32bppArgb))
                using (var g = Graphics.FromImage(bitmap)) {
                    if(size<=24) Tray(g,size);
                    else {
                        g.CompositingMode=CompositingMode.SourceCopy;
                        g.InterpolationMode=InterpolationMode.HighQualityBicubic;
                        g.PixelOffsetMode=PixelOffsetMode.Half;
                        g.DrawImage(master,new Rectangle(0,0,size,size),0,0,master.Width,master.Height,GraphicsUnit.Pixel);
                    }
                    using(var image = new MemoryStream()) {
                        bitmap.Save(image,ImageFormat.Png);
                        image.WriteTo(content);
                    }
                }
                output.Write((byte)(size%256)); output.Write((byte)(size%256));
                output.Write((byte)0); output.Write((byte)0); output.Write((ushort)1); output.Write((ushort)32);
                output.Write((int)(content.Position-offset)); output.Write((int)(6+16*sizes.Length+offset));
            }
            output.Write(content.ToArray());
        }
    }
}
'@
$sourceDirectory = Join-Path $PSScriptRoot '..\src'
[DeskAnchorIcon]::Build((Join-Path $sourceDirectory 'app-icon.png'), (Join-Path $sourceDirectory 'app.ico'))
