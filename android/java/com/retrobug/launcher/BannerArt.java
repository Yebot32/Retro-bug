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
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        boolean kit = t == LauncherTheme.KITKAT;
        p.setShader(new LinearGradient(0,0,0,224,kit
                ? new int[]{0xfff85b51,0xffdd182b,0xffa60621}
                : new int[]{0xff154b99,0xff2485d7,0xff163d83},null,Shader.TileMode.CLAMP));
        canvas.drawRect(0,0,960,224,p);
        p.setShader(null);
        canvas.save();
        canvas.translate(516,111);
        p.setColor(0x10fff6de);
        Path ray = new Path();
        ray.moveTo(0,0);
        ray.lineTo(570,-42);
        ray.lineTo(570,42);
        ray.close();
        for(int i=0;i<24;i++) {
            canvas.drawPath(ray,p);
            canvas.rotate(15);
        }
        canvas.restore();
        if (kit) wrapper(canvas,p);
        else splash(canvas,p);
        return image;
    }

    private static void wrapper(Canvas c, Paint p) {
        c.save();
        c.rotate(-5,516,111);
        p.setColor(0xffa50b15);
        c.drawOval(222,22,820,218,p);
        p.setColor(0xfffffaf2);
        c.drawOval(218,12,816,208,p);
        p.setColor(0xffde0e22);
        c.drawOval(226,20,808,200,p);
        p.setColor(0xfffff5df);
        c.drawOval(230,24,804,196,p);
        p.setColor(0xffe80a1a);
        c.drawOval(239,32,795,188,p);
        c.restore();
        for(int side=0;side<2;side++) {
            c.save();
            c.translate(side==0 ? -110 : 839,side==0 ? 100 : 16);
            c.rotate(side==0 ? -22 : 23);
            for(int i=0;i<3;i++) {
                c.translate(48,0);
                float y=i==1 ? 46 : 3;
                p.setColor(0xff371212);
                c.drawRoundRect(0,y,47,280,7,7,p);
                p.setColor(0xffba6740);
                c.drawRoundRect(2,y+2,43,270,5,5,p);
                p.setColor(0xff76351e);
                c.drawRoundRect(8,y+10,43,270,4,4,p);
                p.setColor(0xff512014);
                c.drawRect(38,y+12,44,270,p);
                for(int n=0;n<3;n++) {
                    p.setColor(n%2==0 ? 0xffffd880 : 0xffd18d42);
                    c.drawRect(6,y+4+n*5,40,y+8+n*5,p);
                }
            }
            c.restore();
        }
    }

    private static void splash(Canvas c, Paint p) {
        for(int x=0;x<960;x+=4) {
            int y=(int)(204+11*Math.sin(.035*x)+8*Math.cos(.09*x)
                    -96*Math.exp(-x/95.)-116*Math.exp((x-960)/85.));
            p.setColor(0xff9cdcff);
            c.drawRect(x,y-7,x+4,224,p);
            p.setColor(0xfffffbef);
            c.drawRect(x,y,x+4,224,p);
        }
        cookie(c,p,869,111,81);
        cookie(c,p,48,157,68);
        cookie(c,p,104,40,33);
    }

    static void cookie(Canvas c, Paint p, float x, float y, float r) {
        c.save();
        c.translate(x,y);
        c.scale(r/80,r/80);
        p.setColor(0xff14101a);
        c.drawCircle(6,13,80,p);
        p.setColor(0xfffffbef);
        c.drawCircle(4,7,79,p);
        p.setColor(0xff17141c);
        c.drawCircle(0,0,80,p);
        p.setColor(0xff443b44);
        for(int n=0;n<36;n++) {
            c.drawRect(-3,-75,3,-63,p);
            c.rotate(10);
        }
        p.setColor(0xff302832);
        c.drawCircle(0,0,57,p);
        p.setColor(0xff19161d);
        c.drawCircle(0,0,52,p);
        // Embossed Android figure.
        p.setColor(0xff625460);
        c.drawArc(-25,-32,25,6,180,180,true,p);
        c.drawRoundRect(-24,-9,24,24,4,4,p);
        for(int side=-1;side<=1;side+=2) {
            c.drawRoundRect(side*31-4,-9,side*31+4,18,4,4,p);
            c.drawRoundRect(side*12-5,20,side*12+5,35,4,4,p);
            c.drawRect(side*16-2,-36,side*16+2,-26,p);
        }
        p.setColor(0xff17141c);
        c.drawCircle(-10,-21,3,p);
        c.drawCircle(10,-21,3,p);
        c.restore();
    }
}
