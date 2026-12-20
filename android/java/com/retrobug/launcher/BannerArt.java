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
        border.addRoundRect(0, 0, 960, 224, 0, 0, Path.Direction.CW);
        canvas.clipPath(border);
        canvas.scale(4, 4);
        sky(canvas, t);
        return image;
    }

    private static void sky(Canvas c, LauncherTheme t) {
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        if (t == LauncherTheme.KITKAT) {
            // Nexus-era folded paper, with a dark seam behind the wordmark.
            c.drawColor(0xff623e84);
            polygon(c,p,0xffef4950, 0,0, 106,0, 0,52);
            polygon(c,p,0xffff8246, 0,0, 46,0, 0,26);
            polygon(c,p,0xffa82b60, 0,52, 106,0, 139,0, 0,56);
            polygon(c,p,0xff392d69, 0,56, 150,0, 201,0, 85,56);
            polygon(c,p,0xff1766ae, 69,56, 202,0, 240,0, 240,56);
            polygon(c,p,0xff1eb6ce, 115,56, 240,5, 240,56);
            polygon(c,p,0xff86ce63, 184,56, 240,30, 240,56);
            polygon(c,p,0xffffc640, 218,56, 240,45, 240,56);
            return;
        }
        // Aerial surf on the rocky Pixel coast.
        p.setShader(new LinearGradient(0,0,235,56,
                new int[]{0xff003951,0xff006780,0xff00a9ac,0xff89efe0},null, Shader.TileMode.CLAMP));
        c.drawRect(0,0,240,56,p);
        p.setShader(null);
        java.util.Random random = new java.util.Random(80);
        for (int i=0;i<1700;i++) {
            p.setColor(i%2==0 ? 0x24ffffff : 0x16002242);
            float x=random.nextFloat()*240, y=random.nextFloat()*56;
            c.drawLine(x,y,x+random.nextFloat()*3,y-1,p);
        }
        for (int y=0;y<56;y++) {
            float coast=223-y*.78f+5*(float)Math.sin(.19*y)+3*(float)Math.sin(.42*y);
            p.setColor(0x66e3ffff);
            c.drawRect(coast-12-random.nextFloat()*5,y,240,y+1,p);
            p.setColor(0xddeaffff);
            c.drawRect(coast-random.nextFloat()*9,y,240,y+1,p);
            p.setColor(0xffffdfa8);
            c.drawRect(coast,y,240,y+1,p);
        }
        for (int i=0;i<85;i++) {
            float x=191+random.nextFloat()*57, y=random.nextFloat()*60;
            if (x+y*.8f<224) continue;
            float r=1+random.nextFloat()*6;
            p.setColor(0xff23343c);
            c.drawCircle(x,y,r,p);
            p.setColor(i%2==0 ? 0xff526166 : 0xff766b61);
            c.drawCircle(x+1,y-1,r*.75f,p);
        }
    }

    private static void polygon(Canvas c, Paint p, int color, float... points) {
        Path path = new Path();
        path.moveTo(points[0], points[1]);
        for (int i=2;i<points.length;i+=2) path.lineTo(points[i],points[i+1]);
        path.close();
        p.setColor(color);
        c.drawPath(path,p);
    }
}
