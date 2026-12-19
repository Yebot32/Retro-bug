// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Shader;

/** Static pixel landscapes. Render once per skin, never on the frame clock. */
final class BannerArt {
    private BannerArt() {}

    static Bitmap resource(Context c, String name) {
        return BitmapFactory.decodeResource(c.getResources(),
                c.getResources().getIdentifier(name, "drawable", c.getPackageName()));
    }

    static Bitmap landscape(Context c, LauncherTheme t) {
        if (t == LauncherTheme.DUSK) return resource(c, "scenery");
        Bitmap image = Bitmap.createBitmap(960, 224, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(image);
        Path border = new Path();
        border.addRoundRect(0, 0, 960, 224, 16, 16, Path.Direction.CW);
        canvas.clipPath(border);
        canvas.scale(4, 4);
        sky(canvas, t);
        return image;
    }

    private static void sky(Canvas c, LauncherTheme t) {
        boolean cocoa = t == LauncherTheme.KITKAT;
        Paint p = new Paint();
        int[] colors = cocoa ? new int[]{0xff88182b,0xffde3942,0xffff8950,0xffffd17b}
                : new int[]{0xff071538,0xff16449d,0xff3289d8,0xff85f4ff};
        p.setShader(new LinearGradient(0,0,0,50,colors,null, Shader.TileMode.CLAMP));
        c.drawRect(0,0,240,56,p);
        p.setShader(null);
        for (int n = 0; n < 33; n++) {
            int x = (n*73+11)%237, y = 2 + n*n*7%29;
            if ((x>47 && x<192 && y>12) || (x>191 && x<217)) continue;
            p.setColor(n%3 == 0 ? 0xffffedb5 : 0x99fffaf1);
            c.drawRect(x,y,x+1,y+1,p);
            if (n%5 == 0) {
                c.drawRect(x-1,y,x+2,y+1,p);
                c.drawRect(x,y-1,x+1,y+2,p);
            }
        }
        // Stepped solar disc or a cream-filled cookie moon.
        disc(c,p,204,15,11,cocoa ? 0x25ffd080 : 0x2879ecff);
        disc(c,p,204,15,8,cocoa ? 0xffffdd80 : 0xfffff7dc);
        if (!cocoa) {
            disc(c,p,204,15,6,0xff142654);
            disc(c,p,204,15,4,0xff264884);
            p.setColor(0xffa5e8ff);
            c.drawRect(203,13,205,17,p);
            c.drawRect(202,14,206,16,p);
            for(int n=0;n<7;n++) {
                p.setColor((40+30*n)<<24 | 0xb6faff);
                c.drawRect(154-2*n,3+n,157-2*n,4+n,p);
            }
        }
        for (int side=0;side<2;side++) {
            c.save();
            if (side==1) { c.translate(240,0); c.scale(-1,1); }
            for(int x=0;x<120;x+=4) {
                int y=25+x/5+(int)(3*Math.sin(.12*x+side));
                p.setColor(cocoa?0xffa83b34:0xff245aa5);
                c.drawRect(x,y,x+4,56,p);
                p.setColor(cocoa?0xff7c2d2b:0xff153979);
                c.drawRect(x,y+5+(x/4)%4,x+4,56,p);
            }
            if (cocoa) {
                // Chocolate ridges with wafer seams and lit bevels.
                for (int k=5;k>=0;k--) {
                    int x=10*k-4, y=19+5*k+(k%2)*4+side*2;
                    p.setColor(0xff481922); c.drawRect(x,y,x+12,56,p);
                    p.setColor(0xffa64735); c.drawRect(x+1,y,x+11,y+2,p);
                    p.setColor(0xff7d302b); c.drawRect(x+2,y+2,x+10,y+9,p);
                    p.setColor(0xffdf7650); c.drawRect(x+2,y+1,x+9,y+2,p);
                    for (int j=y+11;j<56;j+=5) {
                        p.setColor(0xffb45236); c.drawRect(x+1,j,x+11,j+2,p);
                        p.setColor(0xfff9b265); c.drawRect(x+1,j,x+11,j+1,p);
                    }
                }
            } else {
                for (int k=0;k<9;k++) {
                    int x=k*7, y=18+4*k+(k*13+side*9)%10;
                    p.setColor(0xff0c214d);
                    c.drawRect(x,y,x+8,56,p);
                    c.drawRect(x+2,y-3,x+6,y,p);
                    if (k%3==0) c.drawRect(x+3,y-8,x+4,y,p);
                    for (int j=y+2;j<55;j+=4) {
                        p.setColor((j+k)%3==0?0xff88f7fe:0xff2669ae);
                        c.drawRect(x+2,j,x+4,j+2,p);
                        c.drawRect(x+5,j,x+6,j+2,p);
                    }
                }
            }
            p.setColor(cocoa?0xff341520:0xff091735);
            for(int x=0;x<92;x+=6) {
                int y=39+x/5+(int)(2*Math.sin(.13*x+side));
                c.drawRect(x,y,x+6,56,p);
            }
            c.restore();
        }
    }

    private static void disc(Canvas c, Paint p, int x, int y, int r, int color) {
        p.setColor(color);
        for (int dy=-r;dy<r;dy++) {
            int dx = (int)Math.round(Math.sqrt(r*r-(dy+.5)*(dy+.5)));
            c.drawRect(x-dx,y+dy,x+dx,y+dy+1,p);
        }
    }
}
