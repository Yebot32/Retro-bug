// RetroBug contributors. SPDX-License-Identifier: Apache-2.0
// Android BannerScene coordinates and easing, drawn in UIKit's top-left coordinate space.
#import <UIKit/UIKit.h>
#include <algorithm>
#include <cmath>

namespace {
enum { DUSK = 0, KITKAT = 1, OREO = 2 };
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
    void drawCircle(float x, float y, float r) { drawOval(x-r, y-r, x+r, y+r); }
    void stroke(unsigned v, CGFloat w, CGLineCap cap) {
        CGContextSetRGBStrokeColor(ctx, ((v>>16)&255)/255., ((v>>8)&255)/255., (v&255)/255., (v>>24)/255.);
        CGContextSetLineWidth(ctx, w);
        CGContextSetLineCap(ctx, cap);
    }
    void ring(unsigned v, CGFloat w, float x, float y, float r) {
        stroke(v, w, kCGLineCapRound);
        CGContextStrokeEllipseInRect(ctx, CGRectMake(x-r, y-r, 2*r, 2*r));
    }
    // Android's drawArc: an oval's bounds, a start angle and a clockwise sweep in degrees.
    void arc(CGRect oval, float start, float sweep, bool wedge) {
        save();
        translate(CGRectGetMidX(oval), CGRectGetMidY(oval));
        CGMutablePathRef path = CGPathCreateMutable();
        CGAffineTransform unit = CGAffineTransformMakeScale(oval.size.width/2, oval.size.height/2);
        if (wedge) CGPathMoveToPoint(path, &unit, 0, 0);
        CGPathAddRelativeArc(path, &unit, 0, 0, 1, start*M_PI/180, sweep*M_PI/180);
        CGContextAddPath(ctx, path);
        CGPathRelease(path);
        restore();
    }
    void fillArc(unsigned v, CGRect oval, float start, float sweep) {
        arc(oval, start, sweep, true);
        fill(v);
        CGContextFillPath(ctx);
    }
    void strokeArc(unsigned v, CGFloat w, CGRect oval, float start, float sweep) {
        stroke(v, w, kCGLineCapRound);
        arc(oval, start, sweep, false);
        CGContextStrokePath(ctx);
    }
    void roundRect(unsigned v, float x, float y, float r, float b, float radius) {
        fill(v);
        CGRect box = CGRectMake(x, y, r-x, b-y);
        CGPathRef path = CGPathCreateWithRoundedRect(box, std::min<CGFloat>(radius, box.size.width/2),
                                                     std::min<CGFloat>(radius, box.size.height/2), nullptr);
        CGContextAddPath(ctx, path);
        CGContextFillPath(ctx);
        CGPathRelease(path);
    }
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
    const int theme;
    const unsigned GREEN, DARK, INK;
    float breeze = 0, smile = 0;

    explicit Scene(int skin)
        : theme(skin),
          GREEN(skin == KITKAT ? 0xff70361f : skin == OREO ? 0xff8cd54a : 0xffb8e76a),
          DARK(skin == KITKAT ? 0xff401911 : skin == OREO ? 0xff79ad37 : 0xff88bd4d),
          INK(skin == KITKAT ? 0xffffdc92 : skin == OREO ? 0xff122839 : 0xff24384a) {}

    void backdrop(Canvas& c) {
        c.landscape();
        if (theme == OREO) {
            for (int i=0;i<15;i++) {
                float phase=breeze+i*2.3f;
                c.paint.setColor(0xbbfffbee);
                c.drawCircle(122+i*46+6*sin(phase), (i%2==0 ? 176 : 31)+7*sin(phase*2), 4+2*sin(phase));
            }
        } else if (theme == KITKAT) {
            for (int i=0;i<10;i++) {
                float x=(i<5 ? 55 : 624)+i*31+6*sin(breeze+i);
                float y=28+(i*83)%170+9*sin(breeze*2+i);
                float r=5+3*sin(breeze*2+i);
                rect(c,x-r,y-2,2*r,4,0xffffd777);
                rect(c,x-2,y-r,4,2*r,0xffffefbe);
            }
        }
    }

    // Applied inside the existing body and head transforms for every pose.
    void costume(Canvas& c) {
        if (theme == KITKAT) {
            rect(c,-25,-10,50,37,DARK);
            for(int x=-24;x<24;x+=12) {
                rect(c,x,-9,10,34,GREEN);
                rect(c,x,-9,10,3,0xffd08752);
                rect(c,x,-6,2,29,0xffad6040);
                rect(c,x+8,-6,2,31,0xff632b19);
            }
        } else if (theme == OREO) {
            cookieBody(c);
        }
    }

    void cookieBody(Canvas& c) {
        // Shadow, then the cream filling showing below the top biscuit.
        c.paint.setColor(0xff0d0b11);
        c.drawCircle(0,11,25);
        c.paint.setColor(0xfffffdf4);
        c.drawCircle(0,9,24);
        c.fillArc(0xffd9d3c6, CGRectMake(-24,-15,48,48), 20, 140);
        c.paint.setColor(0xfffffdf4);
        c.drawCircle(0,7.5f,23);
        // Top biscuit with a scalloped rim.
        c.paint.setColor(0xff1b1720);
        c.drawCircle(0,6,21.5f);
        for (int i=0;i<20;i++) {
            float a=i*.314159f;
            c.drawCircle(21*sin(a),6+21*sin(a+1.5708f),2.6f);
        }
        c.stroke(0xff5c505c,1.6f,kCGLineCapRound);
        for (int i=0;i<24;i++) {
            float a=i*.261799f, dx=sin(a), dy=sin(a+1.5708f);
            CGContextMoveToPoint(c.ctx,17*dx,6+17*dy);
            CGContextAddLineToPoint(c.ctx,20.5f*dx,6+20.5f*dy);
            CGContextStrokePath(c.ctx);
        }
        c.ring(0xff5c505c,1.6f,0,6,14.5f);
        c.strokeArc(0x66ffffff,2.2f,CGRectMake(-19,-13,38,38),200,60);
        // A stamped flower in the middle, as on a biscuit.
        c.paint.setColor(0xff6a5c6a);
        for (int i=0;i<4;i++) {
            c.save();
            c.rotate(i*90,0,6);
            c.drawOval(-2.6f,-4.5f,2.6f,4.5f);
            c.restore();
        }
        c.save();
        c.rotate(45,0,6);
        for (int i=0;i<4;i++) {
            c.drawCircle(0,-4.5f,1.3f);
            c.rotate(90,0,6);
        }
        c.restore();
    }

    void face(Canvas& c) {
        if (theme == OREO) {
            rect(c,-26,-29,52,15,0xff121722);
            rect(c,-20,-35,40,7,0xff121722);
            rect(c,-23,-28,46,11,0xffe3edf2);
            rect(c,-17,-32,34,7,0xffffffff);
            rect(c,-23,-19,46,2,0xffaebfca);
            rect(c,-14,-31,9,2,0xffbfe6ff);
            rect(c,-19,-27,5,2,0xffbfe6ff);
        } else if (theme == KITKAT) {
            rect(c,-18,-33,36,3,0xffda965e);
            rect(c,-24,-27,4,10,0xffb56944);
            rect(c,-24,-18,48,4,DARK);
        }
    }

    // Long press recalls the spinning KitKat K and Oreo's swimming octopus.
    void easterEgg(Canvas& c, float f, float lift) {
        float size = ease(f,0,.13f)*ease(1-f,0,.13f);
        bool kit = theme == KITKAT;
        float x = 206 - (kit ? 58 : 99)*lift;
        float y = 102 - 64*sin(f*6.283185f)*lift;
        c.save();
        c.translate(x,y);
        c.scale(size,size);
        if (kit) {
            c.rotate(720*f);
            c.paint.setColor(0xffda232a);
            c.drawCircle(0,0,35);
            rect(c,-16,-21,9,42,0xffffffff);
            c.stroke(0xffffffff,9,kCGLineCapButt);
            CGContextMoveToPoint(c.ctx,-10,4);
            CGContextAddLineToPoint(c.ctx,14,-20);
            CGContextMoveToPoint(c.ctx,-4,-3);
            CGContextAddLineToPoint(c.ctx,16,20);
            CGContextStrokePath(c.ctx);
        } else {
            c.rotate(16*sin(f*12));
            c.stroke(0xff121419,6,kCGLineCapRound);
            for (int i=0;i<8;i++) {
                float leg_x=(i-3.5f)*4, leg_y=0;
                for (int k=1;k<=9;k++) {
                    float next=(i-3.5f)*(4+k*.7f)+k*sin(k*.62f+f*19+i*.5f);
                    float end=k*(3.6f-.5f*std::fabs(i-3.5f));
                    CGContextMoveToPoint(c.ctx,leg_x,leg_y);
                    CGContextAddLineToPoint(c.ctx,next,end);
                    CGContextStrokePath(c.ctx);
                    leg_x=next;
                    leg_y=end;
                }
            }
            c.paint.setColor(0xff121419);
            c.drawCircle(0,-13,24);
            c.paint.setColor(0xffffffff);
            c.drawCircle(-9,-12,4);
            c.drawCircle(9,-12,4);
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
        bool special = scene == 5;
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
        for (int i=1; i<8; i++) c.glyph(i);

        c.save();
        c.translate(x,y);
        // The far arm reaches behind the letter before the near hand curls around it.
        c.save();
        c.translate(51*reach,0);
        arm(c,1,hold*12 + 135*toss);
        c.restore();
        rect(c,20,-6,16+51*reach,10,(0x00ffffff & DARK) | ((unsigned)(255*reach)<<24));
        rect(c,-24,-9,48,36,GREEN);
        rect(c,-24,21,48,6,DARK);
        costume(c);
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
        face(c);
        for (int side=-1; side<=1; side+=2) {
            float eye = side*9;
            rect(c,eye-3,-27,6,6-3*hold-3*smile,INK);
            if (smile > 0) {
                rect(c,eye-5,-25,3,4*smile,INK);
                rect(c,eye+2,-25,3,4*smile,INK);
            }
            if (hold>0) rect(c,eye-5*hold,-24,10*hold,3*hold,INK);
            float blush = hug ? hold : std::max(wave, smile);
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
            arm(c,-1,wave*(141 + 22*sin(14*t)) + 130*toss);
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
        if (special && toss > 0) easterEgg(c, progress(t,.28f,1.97f), toss);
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
        backdrop(c);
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
        costume(c);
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
        face(c);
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
        if (theme == OREO) {
            rect(c,-6,4,12,12,0xfffffdf4);
            rect(c,-6,4,12,2,0xffc9d6de);
            rect(c,-6,14,12,2,0xffc9d6de);
        }
        if (theme == KITKAT) rect(c,-6,1,3,16,0xffc47548);
        rect(c,side < 0 ? 0 : -6,-6,6,6,GREEN);
        rect(c,side < 0 ? 0 : -6,18,6,6,GREEN);
        c.restore();
    }
};
// BannerArt: the candy wallpapers, drawn once per theme.
void cookie(Canvas& c, float x, float y, float r) {
    c.save();
    c.translate(x,y);
    c.scale(r/80,r/80);
    c.paint.setColor(0xff14101a);
    c.drawCircle(6,13,80);
    c.paint.setColor(0xfffffbef);
    c.drawCircle(4,7,79);
    c.paint.setColor(0xff17141c);
    c.drawCircle(0,0,80);
    for (int n=0;n<36;n++) {
        Scene::rect(c,-3,-75,6,12,0xff443b44);
        c.rotate(10);
    }
    c.paint.setColor(0xff302832);
    c.drawCircle(0,0,57);
    c.paint.setColor(0xff19161d);
    c.drawCircle(0,0,52);
    // Embossed Android figure.
    c.fillArc(0xff625460, CGRectMake(-25,-32,50,38), 180, 180);
    c.roundRect(0xff625460,-24,-9,24,24,4);
    for (int side=-1;side<=1;side+=2) {
        c.roundRect(0xff625460,side*31-4,-9,side*31+4,18,4);
        c.roundRect(0xff625460,side*12-5,20,side*12+5,35,4);
        Scene::rect(c,side*16-2,-36,4,10,0xff625460);
    }
    c.paint.setColor(0xff17141c);
    c.drawCircle(-10,-21,3);
    c.drawCircle(10,-21,3);
    c.restore();
}

void wrapper(Canvas& c) {
    c.save();
    c.rotate(-5,516,111);
    struct { unsigned color; float x, y, r, b; } ovals[] = {
        {0xffa50b15,222,22,820,218}, {0xfffffaf2,218,12,816,208}, {0xffde0e22,226,20,808,200},
        {0xfffff5df,230,24,804,196}, {0xffe80a1a,239,32,795,188}};
    for (const auto& oval : ovals) {
        c.paint.setColor(oval.color);
        c.drawOval(oval.x, oval.y, oval.r, oval.b);
    }
    c.restore();
    for (int side=0;side<2;side++) {
        c.save();
        c.translate(side==0 ? -110 : 839, side==0 ? 100 : 16);
        c.rotate(side==0 ? -22 : 23);
        for (int i=0;i<3;i++) {
            c.translate(48,0);
            float y = i==1 ? 46 : 3;
            c.roundRect(0xff371212,0,y,47,280,7);
            c.roundRect(0xffba6740,2,y+2,43,270,5);
            c.roundRect(0xff76351e,8,y+10,43,270,4);
            Scene::rect(c,38,y+12,6,270-y-12,0xff512014);
            for (int n=0;n<3;n++) Scene::rect(c,6,y+4+n*5,34,4, n%2==0 ? 0xffffd880 : 0xffd18d42);
        }
        c.restore();
    }
}

void splash(Canvas& c) {
    for (int x=0;x<960;x+=4) {
        int y = (int)(204+11*std::sin(.035*x)+8*std::cos(.09*x)
                      -96*std::exp(-x/95.)-116*std::exp((x-960)/85.));
        Scene::rect(c,x,y-7,4,231-y,0xff9cdcff);
        Scene::rect(c,x,y,4,224-y,0xfffffbef);
    }
    cookie(c,869,111,81);
    cookie(c,48,157,68);
    cookie(c,104,40,33);
}

void wallpaper(Canvas& c, bool kit) {
    c.clip();
    const CGFloat red[] = {0xf8/255.,0x5b/255.,0x51/255.,1, 0xdd/255.,0x18/255.,0x2b/255.,1,
                           0xa6/255.,0x06/255.,0x21/255.,1};
    const CGFloat blue[] = {0x15/255.,0x4b/255.,0x99/255.,1, 0x24/255.,0x85/255.,0xd7/255.,1,
                            0x16/255.,0x3d/255.,0x83/255.,1};
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGGradientRef gradient = CGGradientCreateWithColorComponents(space, kit ? red : blue, nullptr, 3);
    CGContextDrawLinearGradient(c.ctx, gradient, CGPointMake(0,0), CGPointMake(0,224), 0);
    CGGradientRelease(gradient);
    CGColorSpaceRelease(space);
    c.save();
    c.translate(516,111);
    for (int i=0;i<24;i++) {
        c.fill(0x10fff6de);
        CGContextMoveToPoint(c.ctx,0,0);
        CGContextAddLineToPoint(c.ctx,570,-42);
        CGContextAddLineToPoint(c.ctx,570,42);
        CGContextFillPath(c.ctx);
        c.rotate(15);
    }
    c.restore();
    if (kit) wrapper(c);
    else splash(c);
}
} // namespace

extern "C" void RBDrawWallpaper(int theme) {
    Canvas c{UIGraphicsGetCurrentContext(), nil, nil, {}};
    if (!c.ctx) return;
    c.save();
    wallpaper(c, theme == KITKAT);
    c.restore();
}

// index 0-2 are taps, 3 and 4 the shakes, 5 the themed long press; -1 is the themed logo at rest.
extern "C" void RBDrawMascot(UIImage *hills, UIImage *word, int theme, int index, int ms, int duration,
                             float mouth, float breeze) {
    Canvas c{UIGraphicsGetCurrentContext(), hills, word, {}};
    if (!c.ctx || index < -1 || index > 5) return;
    Scene scene(theme);
    scene.breeze = breeze;
    c.save();
    CGContextSetInterpolationQuality(c.ctx, kCGInterpolationLow);
    if (index < 0) {
        // A little closed-eye smile when the library opens.
        scene.smile = theme == DUSK ? 0 : Scene::arc(ms / 1000.f, .38f, 1.65f);
        scene.tap(c,1,0,1000,0);
    } else if (index < 3 || index == 5) {
        scene.tap(c,index,ms,duration,mouth);
    } else {
        scene.draw(c,index == 4,ms,mouth);
    }
    c.restore();
}
