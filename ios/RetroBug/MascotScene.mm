// RetroBug contributors. SPDX-License-Identifier: Apache-2.0
// Android BannerScene coordinates and easing, drawn in UIKit's top-left coordinate space.
#import <UIKit/UIKit.h>
#include <algorithm>
#include <cmath>

namespace {
struct Paint {
    unsigned color = 0;
    CGFloat width = 1;
    void setColor(unsigned value) { color = value; }
    void setAlpha(unsigned alpha) { color = (color & 0xffffffu) | (alpha << 24); }
    void setStrokeWidth(CGFloat w) { width = w; }
};

struct Canvas {
    CGContextRef ctx;
    UIImage *hills;
    UIImage *word;
    Paint paint;
    void save() { CGContextSaveGState(ctx); }
    void restore() { CGContextRestoreGState(ctx); }
    void translate(CGFloat x, CGFloat y) { CGContextTranslateCTM(ctx, x, y); }
    void rotate(CGFloat degrees, CGFloat x = 0, CGFloat y = 0) {
        translate(x,y);
        CGContextRotateCTM(ctx, degrees * M_PI / 180);
        translate(-x,-y);
    }
    void scale(CGFloat sx, CGFloat sy, CGFloat x = 0, CGFloat y = 0) {
        translate(x,y);
        CGContextScaleCTM(ctx, sx, sy);
        translate(-x,-y);
    }
    void clip() {
        [[UIBezierPath bezierPathWithRoundedRect:CGRectMake(0,0,960,224) cornerRadius:16] addClip];
    }
    void landscape() { [hills drawInRect:CGRectMake(0,0,960,224)]; }
    CGRect glyphRect(int i) {
        static constexpr int edges[] = {309,373,429,477,525,589,653,709,761};
        return CGRectMake(edges[i]-2,63,edges[i+1]-edges[i],i == 7 ? 116 : 92);
    }
    void glyph(int i) {
        save();
        CGContextClipToRect(ctx, glyphRect(i));
        [word drawInRect:CGRectMake(0,0,960,224)];
        restore();
    }
    void fill(unsigned v) {
        CGContextSetRGBFillColor(ctx, ((v>>16)&255)/255., ((v>>8)&255)/255., (v&255)/255., (v>>24)/255.);
    }
    void drawOval(float x, float y, float r, float b) {
        fill(paint.color);
        CGContextFillEllipseInRect(ctx, CGRectMake(x,y,r-x,b-y));
    }
    void drawLine(float x, float y, float x2, float y2) {
        unsigned v = paint.color;
        CGContextSetRGBStrokeColor(ctx, ((v>>16)&255)/255., ((v>>8)&255)/255., (v&255)/255., (v>>24)/255.);
        CGContextSetLineWidth(ctx,paint.width);
        CGContextSetLineCap(ctx,kCGLineCapSquare);
        CGContextMoveToPoint(ctx,x,y);
        CGContextAddLineToPoint(ctx,x2,y2);
        CGContextStrokePath(ctx);
    }
};

struct Scene {
    static constexpr unsigned GREEN = 0xffb8e76a, DARK = 0xff88bd4d, INK = 0xff24384a;
    static float progress(float t, float from, float to) { return std::clamp((t-from)/(to-from),0.f,1.f); }
    static float ease(float t, float from, float to) {
        float f = progress(t,from,to);
        return f*f*(3-2*f);
    }
    static float arc(float t, float from, float to) {
        float f = progress(t,from,to);
        return 4*f*(1-f);
    }
    static float sin(float x) { return std::sin(x); }
    static void rect(Canvas& c, float x, float y, float w, float h, unsigned color) {
        c.fill(color);
        CGContextFillRect(c.ctx,CGRectMake(x,y,w,h));
    }
    /** All three taps start and finish in the exact pixel pose of the idle logo. */
    void tap(Canvas& c, int scene, int ms, int duration, float mouth) {
        float t = ms * .001f, left = (duration - ms) * .001f;
        float active = ease(t,0,.36f) * ease(left,0,.42f);
        bool hug = scene == 2;
        float reach = hug ? ease(t,0,.65f) * ease(left,0,.67f) : 0;
        float hold = ease(reach,.50f,1);
        float rock = sin((t-.65f)*4)*hold;
        float wave = scene == 0 ? ease(t,0,.43f)*ease(left,0,.51f) : 0;
        float nod = active * sin(t*7);
        float x = 245 + 26*reach;
        float y = 104 - 10*sin(reach*3.14159265f) - 2*rock - 2*nod;
        c.landscape();
        for (int i=1; i<8; i++) c.glyph(i);

        c.save();
        c.translate(x,y);
        // The far arm reaches behind the letter before the near hand curls around it.
        c.save();
        c.translate(51*reach,0);
        arm(c,1,hold*12);
        c.restore();
        rect(c,20,-6,16+51*reach,10,(0x00ffffff & DARK) | ((unsigned)(255*reach)<<24));
        rect(c,-24,-9,48,36,GREEN);
        rect(c,-24,21,48,6,DARK);
        for (int side=-1; side<=1; side+=2) {
            c.save();
            if (side < 0) c.rotate(34*hold,-12,27);
            rect(c,side*12-6,27,12,12,GREEN);
            rect(c,side*12-6,33,12,6,DARK);
            c.restore();
        }
        c.save();
        c.translate(6*hold,-mouth);
        c.rotate(12*hold + rock + (hug ? 0 : 3*nod),6,-3);
        rect(c,-24,-27,48,12,GREEN);
        rect(c,-18,-33,36,6,GREEN);
        rect(c,-12,-39,6,6,GREEN);
        rect(c,6,-39,6,6,GREEN);
        for (int side=-1; side<=1; side+=2) {
            float eye = side*9;
            rect(c,eye-3,-27,6,6-3*hold,INK);
            if (hold>0) rect(c,eye-5*hold,-24,10*hold,3*hold,INK);
            float blush = hug ? hold : wave;
            rect(c,side*15-3,-21,6,4,((unsigned)(255*blush)<<24) | 0x00ffba85);
        }
        c.restore();
        c.restore();

        c.save();
        c.paint.setAlpha(255); // The cheek fade must never change the opacity of the wordmark.
        c.translate(-8*hold,0);
        c.rotate(-8*hold+rock,309,145);
        c.glyph(0);
        c.restore();

        c.save();
        c.translate(x,y);
        if (!hug) {
            // Raise the same arm that waves, then lower it along the reverse arc.
            arm(c,-1,wave*(141 + 22*sin(14*t)));
        } else {
            // Bend at the elbow as the forearm comes across the front of the R.
            float elbowX = -36+32*reach, elbowY = 7+9*reach;
            float handX = -36+84*reach, handY = 9-11*hold;
            c.paint.setStrokeWidth(12);
            c.paint.setColor(GREEN);
            c.drawLine(-36,3,elbowX,elbowY);
            c.drawLine(elbowX,elbowY,handX,handY);
            rect(c,-36,-9,6,6,GREEN);
            rect(c,handX,handY+6,6,6,GREEN);
            if (hold>0) {
                float a = hold*hold;
                unsigned outline = ((unsigned)(255*a)<<24) | (INK & 0xffffff);
                unsigned hand = ((unsigned)(255*a)<<24) | (GREEN & 0xffffff);
                rect(c,37,-12,21,19,outline);
                rect(c,40,-9,15,13,hand);
                rect(c,65,-18,28,19,outline);
                rect(c,68,-15,22,13,hand);
                float top = -57 - 5*rock;
                unsigned pink = ((unsigned)(255*a)<<24) | 0x00ff9ca9;
                rect(c,10,top,8,5,pink);
                rect(c,22,top,8,5,pink);
                rect(c,10,top+5,20,5,pink);
                rect(c,14,top+10,12,4,pink);
                rect(c,18,top+14,4,4,pink);
            }
        }
        c.restore();
    }

    void draw(Canvas& c, bool angry, int ms, float mouth) {
        float t = std::max(0, ms - 12) * .001f;
        float impact = angry ? 1.82f : 2.96f;
        float hit = arc(t, impact, impact + .16f);
        float rumble = ease(t, 0, .23f) * (1 - ease(t, angry ? .78f : 1.50f, angry ? 1.52f : 2.65f));
        float wave = sin(20*t) + .18f*sin(32*t);
        c.save();
        if (rumble > 0 || hit > 0) c.clip();
        c.save();
        c.translate(11*wave*rumble, 5*sin(24*t)*rumble + 6*hit);
        float zoom = 1 + .09f*rumble + .065f*hit;
        c.scale(zoom, zoom, 480, 112);
        c.landscape();
        c.restore();

        for (int i = 1; i < 8; i++) {
            CGRect g = c.glyphRect(i);
            float ripple = arc(t, impact + .038f*i, impact + .038f*i + .28f);
            float phase = t*19 - i*.74f;
            c.save();
            c.translate(-5*wave*rumble, 9*rumble*sin(phase) - 8*ripple);
            c.rotate(6*rumble*sin(phase + .9f) + 3*ripple, CGRectGetMidX(g), CGRectGetMidY(g));
            c.glyph(i);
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
        c.paint.setColor(0x55232146);
        c.paint.setAlpha((int)(80*shadow));
        c.drawOval(x-32-12*down, 168, x+32+12*down, 177);
        c.paint.setAlpha(255);
        c.save();
        c.translate(x,y);
        c.rotate(angle);
        float squash = hit*.18f + .13f*sigh + .12f*arc(t,3.21f,3.62f);
        c.translate(0,39*squash);
        c.scale(1+.4f*squash,1-squash);
        float flap = 85*rumble + 51*jump + 22*down + 40*recovery;
        arm(c,-1,flap+26*rumble*sin(25*t)+46*alarm+30*push);
        float grip = angry ? ease(t,3.42f,3.72f) - ease(t,4.98f,5.35f) : 0;
        float swing = flap-26*rumble*sin(25*t)+80*alarm+106*push;
        if (grip == 0) arm(c,1,swing);
        rect(c,-24,-9,48,36,GREEN);
        rect(c,-24,21,48,6,DARK);
        for (int side = -1; side <= 1; side += 2) {
            c.save();
            c.rotate(side*(27*jump+30*recovery)+rumble*20*sin(17*t),side*12,27);
            rect(c,side*12-6,27,12,12,GREEN);
            rect(c,side*12-6,33,12,6,DARK);
            c.restore();
        }
        c.translate(0,-mouth);
        c.rotate(-6*rumble*sin(14*t+.7f) + 8*sigh,0,-14);
        rect(c,-24,-27,48,12,GREEN);
        rect(c,-18,-33,36,6,GREEN);
        rect(c,-12,-39,6,6,GREEN);
        rect(c,6,-39,6,6,GREEN);
        float blink = ease(t,impact-.045f,impact+.04f) - ease(t,impact+.27f,impact+.38f);
        float closed = std::max(blink,ease(sigh,.24f,.58f));
        for (int side = -1; side <= 1; side += 2) {
            float eye = side*9;
            rect(c,eye-3-2*closed,-27+3*closed,6+4*closed,6-3*closed,INK);
            if (alarm > 0) {
                c.save();
                c.rotate(-side*28*alarm,eye,-29);
                rect(c,eye-6,-29-3*alarm,12,4*alarm,INK);
                c.restore();
            }
        }
        c.restore();

        c.save();
        c.translate(rx-309,ry-145);
        c.rotate(rAngle,309,145);
        c.glyph(0);
        c.restore();

        if (grip > 0) {
            // Interpolate the right hand from its swinging position to a moving point on the R.
            float a = rAngle * .017453293f, shoulder = angle * .017453293f;
            float lever = 72 - 26*right;
            float hx = rx + lever*sin(a), hy = ry - lever*(float)std::cos(a);
            float ax = x + 36*(float)std::cos(shoulder) + 3*sin(shoulder);
            float ay = y + 36*sin(shoulder) - 3*(float)std::cos(shoulder);
            float rest = shoulder - swing*.017453293f;
            float handX = ax - 15*sin(rest)*(1-grip) + (hx-ax)*grip;
            float handY = ay + 15*(float)std::cos(rest)*(1-grip) + (hy-ay)*grip;
            c.paint.setColor(GREEN);
            c.paint.setStrokeWidth(11);
            c.drawLine(ax,ay,handX,handY);
            rect(c,handX-7,handY-7,14,14,DARK);
            rect(c,handX-6,handY-7,12,11,GREEN);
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

    void arm(Canvas& c,int side,float swing) {
        c.save();
        c.translate(side*36,-3);
        c.rotate(-side*swing);
        rect(c,-6,0,12,18,GREEN);
        rect(c,side < 0 ? 0 : -6,-6,6,6,GREEN);
        rect(c,side < 0 ? 0 : -6,18,6,6,GREEN);
        c.restore();
    }
};
} // namespace

extern "C" void RBDrawMascot(UIImage *hills, UIImage *word, int index, int ms, int duration, float mouth) {
    Canvas c{UIGraphicsGetCurrentContext(), hills, word, {}};
    if (!c.ctx || index < 0 || index > 4) return;
    Scene scene;
    c.save();
    CGContextSetInterpolationQuality(c.ctx, kCGInterpolationLow);
    if (index < 3) scene.tap(c,index,ms,duration,mouth);
    else scene.draw(c,index == 4,ms,mouth);
    c.restore();
}
