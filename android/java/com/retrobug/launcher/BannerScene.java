// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;

/** Time-based animation in the original banner's 960 x 224 coordinates. */
final class BannerScene {
    private final LauncherTheme theme;
    private final int body, shade, ink;
    private static final int[] LEFT = {309,373,429,477,525,589,653,709,761};
    private final Rect[] glyphs = new Rect[8];
    // Canvas.restore() does not restore Paint. Keep sprite fades out of subsequent bitmap draws.
    private final Paint bitmapPaint = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final Paint paint = new Paint();
    private final Bitmap hills, word;
    private final Path clip = new Path();

    BannerScene(Context c) {
        this(BannerArt.landscape(c, HoloTheme.theme), BannerArt.resource(c, "letters"), HoloTheme.theme);
    }

    BannerScene(Bitmap hills, Bitmap word) {
        this(hills, word, LauncherTheme.DUSK);
    }

    BannerScene(Bitmap hills, Bitmap word, LauncherTheme skin) {
        theme = skin;
        boolean kit = skin == LauncherTheme.KITKAT;
        boolean oreo = skin == LauncherTheme.OREO;
        body = kit ? 0xffa4c639 : oreo ? 0xffc6ff60 : 0xffb8e76a;
        shade = kit ? 0xff668919 : oreo ? 0xff79ad37 : 0xff88bd4d;
        ink = kit ? 0xffffffff : oreo ? 0xff122839 : 0xff24384a;
        this.hills = hills;
        this.word = word;
        clip.addRoundRect(0, 0, 960, 224, 16, 16, Path.Direction.CW);
        // Keep transparent padding on both sides so filtered rotation cannot sample a neighbour.
        for (int i = 0; i < glyphs.length; i++)
            glyphs[i] = new Rect(LEFT[i]-2, 63, LEFT[i+1]-2, i == 7 ? 179 : 155);
    }

    private float breeze;

    void setBreeze(long ms) {
        breeze = ms % 6000 / 6000f * 6.283185f;
    }

    private void backdrop(Canvas c) {
        c.drawBitmap(hills,0,0,bitmapPaint);
        if (theme == LauncherTheme.OREO) {
            for (int i=0;i<20;i++) {
                float phase=breeze+i*2.3f;
                float x=160+i*31+15*sin(phase);
                float y=167+(i%4)*12+3*sin(phase*2);
                rect(c,x,y,18+9*sin(phase),4,0xbafff5cf);
                rect(c,x+7,y-4,9,4,0x9976fff7);
            }
        } else if (theme == LauncherTheme.KITKAT) {
            for (int i=0;i<13;i++) {
                float x=36+i*72+6*sin(breeze+i);
                float y=29+(i*17)%22+9*sin(breeze*2+i);
                float r=4+3*sin(breeze*2+i);
                int color=i%2==0 ? 0xffffdf96 : 0xff76efff;
                rect(c,x-r,y-2,2*r,4,color);
                rect(c,x-2,y-r,4,2*r,color);
            }
        }
    }

    private void costumeTail(Canvas c) {
        if (theme == LauncherTheme.DUSK) return;
        boolean cape = theme == LauncherTheme.OREO;
        for (int i=0;i<17;i++) {
            float y=-9+i*(cape ? .95f : .28f)+i*.45f*sin(breeze*3-i*.43f);
            float h=cape ? 9+i*1.7f : 11;
            rect(c,-24-i*4,y,5,h,cape ? 0xffe74739 : 0xffff543f);
            rect(c,-24-i*4,y+h-4,5,4,cape ? 0xff972348 : 0xffffba45);
        }
    }

    private static float progress(float t, float from, float to) {
        return Math.min(1f, Math.max(0f, (t - from) / (to - from)));
    }

    private static float ease(float t, float from, float to) {
        float f = progress(t, from, to);
        return f * f * (3 - 2 * f);
    }

    private static float sin(float x) { return (float) Math.sin(x); }

    private static float arc(float t, float from, float to) {
        float f = progress(t, from, to);
        return 4 * f * (1 - f);
    }

    private void rect(Canvas c, float x, float y, float w, float h, int color) {
        paint.setColor(color);
        c.drawRect(x, y, x+w, y+h, paint);
    }

    /** All three taps start and finish in the exact pixel pose of the idle logo. */
    void tap(Canvas c, int scene, int ms, int duration, float mouth) {
        float t = ms * .001f, left = (duration - ms) * .001f;
        float active = ease(t,0,.36f) * ease(left,0,.42f);
        boolean hug = scene == 2;
        boolean special = scene == 5;
        float toss = special ? arc(t,.28f,1.97f) : 0;
        float reach = hug ? ease(t,0,.65f) * ease(left,0,.67f) : 0;
        float hold = ease(reach,.50f,1);
        float rock = sin((t-.65f)*4)*hold;
        float wave = scene == 0 ? ease(t,0,.43f)*ease(left,0,.51f) : 0;
        float nod = active * sin(t*7);
        float x = 245 + 26*reach;
        float y = 104 - 10*sin(reach*3.14159265f) - 2*rock - 2*nod;
        if (special) {
            y -= 19*arc(t,.28f,.85f) + 8*arc(t,1.86f,2.25f);
            y += 5*arc(t,0,.28f) + 4*arc(t,.85f,1.08f);
        }
        backdrop(c);
        for (int i=1; i<glyphs.length; i++) c.drawBitmap(word,glyphs[i],glyphs[i],bitmapPaint);

        c.save();
        c.translate(x,y);
        costumeTail(c);
        // The far arm reaches behind the letter before the near hand curls around it.
        c.save();
        c.translate(51*reach,0);
        arm(c,1,hold*12 + 135*toss);
        c.restore();
        rect(c,20,-6,16+51*reach,10,(0x00ffffff & shade) | ((int)(255*reach)<<24));
        rect(c,-24,-9,48,36,body);
        rect(c,-24,21,48,6,shade);
        costume(c);
        for (int side=-1; side<=1; side+=2) {
            c.save();
            if (side < 0) c.rotate(34*hold,-12,27);
            rect(c,side*12-6,27,12,12,body);
            rect(c,side*12-6,33,12,6,shade);
            c.restore();
        }
        c.save();
        c.translate(6*hold,-mouth);
        c.rotate(12*hold + rock + (hug ? 0 : 3*nod),6,-3);
        rect(c,-24,-27,48,12,body);
        rect(c,-18,-33,36,6,body);
        rect(c,-12,-39,6,6,body);
        rect(c,6,-39,6,6,body);
        face(c);
        for (int side=-1; side<=1; side+=2) {
            float eye = side*9;
            rect(c,eye-3,-27,6,6-3*hold,ink);
            if (hold>0) rect(c,eye-5*hold,-24,10*hold,3*hold,ink);
            float blush = hug ? hold : wave;
            rect(c,side*15-3,-21,6,4,((int)(255*blush)<<24) | 0x00ffba85);
        }
        c.restore();
        c.restore();

        c.save();
        c.translate(-8*hold,0);
        c.rotate(-8*hold+rock,309,145);
        c.drawBitmap(word,glyphs[0],glyphs[0],bitmapPaint);
        c.restore();

        c.save();
        c.translate(x,y);
        if (!hug) {
            // Raise the same arm that waves, then lower it along the reverse arc.
            arm(c,-1,wave*(141 + 22*sin(14*t)) + 130*toss);
        } else {
            // Bend at the elbow as the forearm comes across the front of the R.
            float elbowX = -36+32*reach, elbowY = 7+9*reach;
            float handX = -36+84*reach, handY = 9-11*hold;
            paint.setStrokeWidth(12);
            paint.setStrokeCap(Paint.Cap.SQUARE);
            paint.setColor(body);
            c.drawLine(-36,3,elbowX,elbowY,paint);
            c.drawLine(elbowX,elbowY,handX,handY,paint);
            rect(c,-36,-9,6,6,body);
            rect(c,handX,handY+6,6,6,body);
            if (hold>0) {
                float a = hold*hold;
                int outline = ((int)(255*a)<<24) | (ink & 0xffffff);
                int hand = ((int)(255*a)<<24) | (body & 0xffffff);
                rect(c,37,-12,21,19,outline);
                rect(c,40,-9,15,13,hand);
                rect(c,65,-18,28,19,outline);
                rect(c,68,-15,22,13,hand);
                float top = -57 - 5*rock;
                int pink = ((int)(255*a)<<24) | 0x00ff9ca9;
                rect(c,10,top,8,5,pink);
                rect(c,22,top,8,5,pink);
                rect(c,10,top+5,20,5,pink);
                rect(c,14,top+10,12,4,pink);
                rect(c,18,top+14,4,4,pink);
            }
        }
        c.restore();
        if (special && toss > 0) easterEgg(c, progress(t,.28f,1.97f), toss);
    }

    // Applied inside the existing body and head transforms for every pose.
    private void costume(Canvas c) {
        if (theme == LauncherTheme.KITKAT) {
            rect(c,-24,-8,48,31,0xff45215f);
            rect(c,-25,-10,50,9,0xffff543f);
            rect(c,-24,17,48,5,0xff22deeb);
            rect(c,-7,2,14,12,0xffffc153);
            rect(c,-3,5,6,6,0xffec3845);
        } else if (theme == LauncherTheme.OREO) {
            rect(c,-24,-9,48,32,0xff192635);
            paint.setColor(0xffffb300);
            c.drawCircle(0,7,14,paint);
            paint.setColor(0xff192635);
            c.drawCircle(0,7,8,paint);
        }
    }

    private void face(Canvas c) {
        if (theme == LauncherTheme.OREO) {
            rect(c,-24,-30,48,13,0xff182634);
            rect(c,-18,-27,36,7,0xfff5f6ed);
        }
    }

    // Long press recalls the spinning KitKat K and Oreo's swimming octopus.
    private void easterEgg(Canvas c, float f, float lift) {
        float size = ease(f,0,.13f)*ease(1-f,0,.13f);
        boolean kit = theme == LauncherTheme.KITKAT;
        float x = 206 - (kit ? 58 : 99)*lift;
        float y = 102 - 64*sin(f*6.283185f)*lift;
        c.save();
        c.translate(x,y);
        c.scale(size,size);
        if (kit) {
            c.rotate(720*f);
            paint.setColor(0xffda232a);
            c.drawCircle(0,0,35,paint);
            rect(c,-16,-21,9,42,0xffffffff);
            paint.setStrokeWidth(9);
            paint.setStrokeCap(Paint.Cap.BUTT);
            paint.setColor(0xffffffff);
            c.drawLine(-10,4,14,-20,paint);
            c.drawLine(-4,-3,16,20,paint);
        } else {
            c.rotate(16*sin(f*12));
            paint.setColor(0xff121419);
            paint.setStrokeWidth(6);
            paint.setStrokeCap(Paint.Cap.ROUND);
            for (int i=0;i<8;i++) {
                float leg_x=(i-3.5f)*4, leg_y=0;
                for (int k=1;k<=9;k++) {
                    float next=(i-3.5f)*(4+k*.7f)+k*sin(k*.62f+f*19+i*.5f);
                    float end=k*(3.6f-.5f*Math.abs(i-3.5f));
                    c.drawLine(leg_x,leg_y,next,end,paint);
                    leg_x=next;
                    leg_y=end;
                }
            }
            c.drawCircle(0,-13,24,paint);
            paint.setColor(0xffffffff);
            c.drawCircle(-9,-12,4,paint);
            c.drawCircle(9,-12,4,paint);
        }
        c.restore();
        float burst = arc(f,.36f,.78f);
        if (burst > 0) {
            for (int n=0;n<7;n++) {
                float a=n*6.283185f/7;
                float radius=27+42*progress(f,.36f,.78f);
                float sx=x+radius*sin(a), sy=y+radius*sin(a+1.57f);
                float r=7*burst;
                rect(c,sx-r,sy-r/3,2*r,2*r/3,0xffffec9e);
                rect(c,sx-r/3,sy-r,2*r/3,2*r,0xffffec9e);
            }
        }
    }

    void draw(Canvas c, boolean angry, int ms, float mouth) {
        float t = Math.max(0, ms - 12) * .001f;
        float impact = angry ? 1.82f : 2.96f;
        float hit = arc(t, impact, impact + .16f);
        float rumble = ease(t, 0, .23f) * (1 - ease(t, angry ? .78f : 1.50f, angry ? 1.52f : 2.65f));
        float wave = sin(20*t) + .18f*sin(32*t);
        c.save();
        if (rumble > 0 || hit > 0) c.clipPath(clip);
        c.save();
        c.translate(11*wave*rumble, 5*sin(24*t)*rumble + 6*hit);
        float zoom = 1 + .09f*rumble + .065f*hit;
        c.scale(zoom, zoom, 480, 112);
        backdrop(c);
        c.restore();

        for (int i = 1; i < glyphs.length; i++) {
            Rect g = glyphs[i];
            float ripple = arc(t, impact + .038f*i, impact + .038f*i + .28f);
            float phase = t*19 - i*.74f;
            c.save();
            c.translate(-5*wave*rumble, 9*rumble*sin(phase) - 8*ripple);
            c.rotate(6*rumble*sin(phase + .9f) + 3*ripple, g.centerX(), g.centerY());
            c.drawBitmap(word, g, g, bitmapPaint);
            c.restore();
        }

        float topple = progress(t, 1.17f, 1.82f);
        float right = ease(t, 3.68f, 4.94f);
        float tilt = angry ? -84*topple*topple + 84*right + 6*arc(t, 1.82f, 1.98f)
                - 2*arc(t, 1.98f, 2.12f) + 5*arc(t, 4.94f, 5.11f) - 2*arc(t, 5.11f, 5.29f) : 0;
        float rAngle = tilt + 7*rumble*sin(19*t);
        float rx = 309 - 5*wave*rumble, ry = 145 + 6*rumble*sin(22*t);
        float fall = progress(t, angry ? 1.68f : 2.48f, impact);
        float down = fall*fall - ease(t, angry ? 3.62f : 3.36f, angry ? 4.55f : 4.09f);
        float recovery = angry ? arc(t, 3.62f, 4.55f) : arc(t, 3.36f, 4.09f);
        float jump = angry ? arc(t, .38f, .75f) : arc(t,.11f,.56f) + arc(t,.61f,1.03f) + arc(t,1.05f,1.62f);
        float push = angry ? ease(t, 3.56f, 4.51f) - ease(t, 4.97f, 5.53f) : 0;
        float sigh = angry ? 0 : arc(t, 4.31f, 5.30f);
        float x = 245 - 8*rumble*wave - (angry ? 12 : 48)*down + 24*push - (angry ? 17*recovery : 0);
        float y = 104 + (angry ? 43 : 46)*down - 12*jump - 9*arc(t,impact,impact+.24f)
                - 15*recovery + 5*sigh - 4*arc(t,4.09f,4.35f)*(angry ? 0 : 1);
        float alarm = angry ? ease(t,.08f,.26f) - ease(t,1.45f,1.72f) : 0;
        float angle = -88*down + 10*rumble*sin(14*t) + 9*push + 5*sigh
                + (angry ? -8*alarm : 17*arc(t,2.14f,2.57f) + 9*arc(t,4.09f,4.36f));
        float shadow = ease(t,0,.23f) - ease(t,5.11f,5.56f);
        paint.setColor(0x55232146);
        paint.setAlpha((int)(80*shadow));
        c.drawOval(x-32-12*down, 168, x+32+12*down, 177, paint);
        paint.setAlpha(255);
        c.save();
        c.translate(x,y);
        c.rotate(angle);
        float squash = hit*.18f + .13f*sigh + .12f*arc(t,3.21f,3.62f);
        c.translate(0,39*squash);
        c.scale(1+.4f*squash,1-squash);
        costumeTail(c);
        float flap = 85*rumble + 51*jump + 22*down + 40*recovery;
        arm(c,-1,flap+26*rumble*sin(25*t)+46*alarm+30*push);
        float grip = angry ? ease(t,3.42f,3.72f) - ease(t,4.98f,5.35f) : 0;
        float swing = flap-26*rumble*sin(25*t)+80*alarm+106*push;
        if (grip == 0) arm(c,1,swing);
        rect(c,-24,-9,48,36,body);
        rect(c,-24,21,48,6,shade);
        costume(c);
        for (int side = -1; side <= 1; side += 2) {
            c.save();
            c.rotate(side*(27*jump+30*recovery)+rumble*20*sin(17*t),side*12,27);
            rect(c,side*12-6,27,12,12,body);
            rect(c,side*12-6,33,12,6,shade);
            c.restore();
        }
        c.translate(0,-mouth);
        c.rotate(-6*rumble*sin(14*t+.7f) + 8*sigh,0,-14);
        rect(c,-24,-27,48,12,body);
        rect(c,-18,-33,36,6,body);
        rect(c,-12,-39,6,6,body);
        rect(c,6,-39,6,6,body);
        face(c);
        float blink = ease(t,impact-.045f,impact+.04f) - ease(t,impact+.27f,impact+.38f);
        float closed = Math.max(blink,ease(sigh,.24f,.58f));
        for (int side = -1; side <= 1; side += 2) {
            float eye = side*9;
            rect(c,eye-3-2*closed,-27+3*closed,6+4*closed,6-3*closed,ink);
            if (alarm > 0) {
                c.save();
                c.rotate(-side*28*alarm,eye,-29);
                rect(c,eye-6,-29-3*alarm,12,4*alarm,ink);
                c.restore();
            }
        }
        c.restore();

        c.save();
        c.translate(rx-309,ry-145);
        c.rotate(rAngle,309,145);
        c.drawBitmap(word,glyphs[0],glyphs[0],bitmapPaint);
        c.restore();

        if (grip > 0) {
            // Interpolate the right hand from its swinging position to a moving point on the R.
            float a = rAngle * .017453293f, shoulder = angle * .017453293f;
            float lever = 72 - 26*right;
            float hx = rx + lever*sin(a), hy = ry - lever*(float)Math.cos(a);
            float ax = x + 36*(float)Math.cos(shoulder) + 3*sin(shoulder);
            float ay = y + 36*sin(shoulder) - 3*(float)Math.cos(shoulder);
            float rest = shoulder - swing*.017453293f;
            float handX = ax - 15*sin(rest)*(1-grip) + (hx-ax)*grip;
            float handY = ay + 15*(float)Math.cos(rest)*(1-grip) + (hy-ay)*grip;
            paint.setColor(body);
            paint.setStrokeWidth(11);
            paint.setStrokeCap(Paint.Cap.SQUARE);
            c.drawLine(ax,ay,handX,handY,paint);
            rect(c,handX-7,handY-7,14,14,shade);
            rect(c,handX-6,handY-7,12,11,body);
        }
        float burst = progress(t,impact,impact+.46f);
        if (burst > 0 && burst < 1) {
            for (int i=0;i<5;i++) {
                float dx = (i-2)*(23+24*burst);
                float dy = 115 - (50+11*(i%2))*arc(burst,0,1) + burst*25;
                float size = 7*(1-burst)*ease(burst,0,.12f);
                rect(c,x+dx-size,dy-size/3,2*size,2*size/3,0xffffedb6);
                rect(c,x+dx-size/3,dy-size,2*size/3,2*size,0xffffedb6);
            }
        }
        c.restore();
    }

    private void arm(Canvas c,int side,float swing) {
        c.save();
        c.translate(side*36,-3);
        c.rotate(-side*swing);
        rect(c,-6,0,12,18,body);
        rect(c,side < 0 ? 0 : -6,-6,6,6,body);
        rect(c,side < 0 ? 0 : -6,18,6,6,body);
        c.restore();
    }
}
