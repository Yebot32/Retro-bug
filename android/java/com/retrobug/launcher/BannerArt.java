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

/** Static launcher wallpapers. Render once per skin, never on the frame clock. */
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
        boolean ocean = t == LauncherTheme.OREO;
        Paint p = new Paint();
        int[] sky = ocean ? new int[]{0xff235394,0xff39bad1,0xffffd68a}
                : new int[]{0xff472281,0xffb13480,0xffff684e,0xffffce65};
        p.setShader(new LinearGradient(0,0,0,35,sky,null,Shader.TileMode.CLAMP));
        c.drawRect(0,0,240,56,p);
        p.setShader(null);
        java.util.Random rng = new java.util.Random(44);
        for (int i=0;i<47;i++) {
            int x=rng.nextInt(240), y=rng.nextInt(16);
            p.setColor(0xbbfff3cf);
            c.drawRect(x,y,x+1,y+1,p);
        }
        for (int i=0;i<14;i++) {
            int x=rng.nextInt(240), y=10+rng.nextInt(21);
            p.setColor(ocean ? 0x66fffadf : 0x66ff9b95);
            c.drawRect(x-8,y,x+12,y+1,p);
            c.drawRect(x-4,y-2,x+5,y,p);
        }
        for (int r=18;r>=10;r-=4) {
            p.setColor(r==10 ? 0xffffefad : 0x33ffbb54);
            for (int y=-r;y<r;y++) {
                int dx=(int)Math.round(Math.sqrt(r*r-(y+.5)*(y+.5)));
                if (r!=10 || y<4 || y%3!=0) c.drawRect(201-dx,19+y,201+dx,20+y,p);
            }
        }
        if (ocean) coast(c,p,rng);
        else mountains(c,p);
    }

    private static void mountains(Canvas c, Paint p) {
        // Faceted ridges echo the diagonal colour bands of the Nexus wallpaper.
        int[] colors={0xffed4358,0xffff9350,0xff9f3270,0xffe14b74,
                0xff413185,0xff7252bd,0xff20183f,0xff178baf};
        for (int layer=0;layer<4;layer++) {
            for (int x=0;x<240;x++) {
                int period=39+layer*7;
                int phase=(x+12*layer+7)%period;
                int slope=Math.abs(phase-period/2);
                int y=10+layer*7+slope*3/4+Math.min(x,240-x)/6;
                p.setColor(colors[layer*2+(phase<period/2 ? 0 : 1)]);
                c.drawRect(x,y,x+1,56,p);
            }
        }
        p.setColor(0xff21163e);
        for (int i=0;i<16;i++) {
            int x=i<8 ? i*6 : 239-(i-8)*6;
            int top=25+(i%8)*3+(i*7)%9;
            for(int y=top;y<56;y++) {
                int w=Math.min(7,(y-top)/3-(y-top)%5/3);
                c.drawRect(x-w,y,x+w+1,y+1,p);
            }
        }
    }

    private static void coast(Canvas c, Paint p, java.util.Random rng) {
        for (int x=0;x<240;x++) {
            int y=27+(int)(4*Math.sin(x*.12)+2*Math.cos(x*.3));
            p.setColor(0xff328592);
            c.drawRect(x,y,x+1,33,p);
        }
        p.setShader(new LinearGradient(0,32,0,56,0xff107ea0,0xff42eacc,Shader.TileMode.CLAMP));
        c.drawRect(0,32,240,56,p);
        p.setShader(null);
        for(int i=0;i<106;i++) {
            int x=rng.nextInt(240), y=32+rng.nextInt(24);
            p.setColor(0x888ffff0);
            c.drawRect(x,y,x+1+rng.nextInt(5),y+1,p);
        }
        for(int y=32;y<55;y+=2) {
            int w=2+rng.nextInt(9);
            p.setColor(0xffffe09a);
            c.drawRect(201-w,y,201+w,y+1,p);
        }
        for(int x=0;x<240;x++) {
            int y=39+Math.min(x,239-x)/3+(int)(2*Math.sin(x*.17));
            p.setColor(0xfffff3c8);
            c.drawRect(x,y,x+1,56,p);
            p.setColor(0xffedab69);
            c.drawRect(x,y+2,x+1,56,p);
            p.setColor(0xff103a52);
            c.drawRect(x,y+6,x+1,56,p);
        }
        palm(c,p,15,12,1);
        palm(c,p,30,27,-1);
        palm(c,p,228,18,-1);
    }

    private static void palm(Canvas c, Paint p, int x, int y, int dir) {
        p.setColor(0xff102e49);
        for(int i=0;i<56-y;i++) {
            int base=x-dir*i*i/115;
            c.drawRect(base-1,y+i,base+2,y+i+1,p);
        }
        for(int n=-3;n<=3;n++) {
            if(n==0) continue;
            for(int i=0;i<15;i++) {
                int u=x+n*i/3, v=y+i*i/15-i*(4-Math.abs(n))/2;
                c.drawRect(u-1,v,u+2,v+3+(i%3),p);
            }
        }
    }
}
