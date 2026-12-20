"""Original looping 48 by 34 weather sprites for flash and Cube Desk."""
from itertools import groupby
from math import cos, sin, pi, sqrt
from pathlib import Path
import sys

NAMES = ("sun", "moon", "fair", "night", "cloud", "fog", "rain", "snow", "storm")
FRAMES = 48
FRAME_MS = 100
SUN = ("ab4121","ec5f19","f9881c","ffae20","ffce33","ffdf53","fff486","ffffcf")
ICE = ("284486","366ab4","5894d6","7dbce5","b0dff5","d2f0ff","ebfcff","ffffff")
DARK = ("212e5f","303f79","46589b","6279b6","7a96cc","9fbade","bfdff2","e4f1ff")


def sprite(kind, frame=0):
    grid = [[None] * 48 for _ in range(34)]
    phase = 2*pi*(frame % FRAMES)/FRAMES

    def dot(x, y, c):
        if 0 <= x < 48 and 0 <= y < 34:
            grid[y][x] = c

    def star(x, y, c, size=1):
        for d in range(-size, size + 1):
            dot(x+d, y, c)
            dot(x, y+d, c)
        dot(x,y,"ffffff")

    def glint(x, y, c, offset):
        # The single-pixel stars stay dim between short, staggered sparkles.
        t = (frame + offset) % 24
        if t < 6:
            star(x,y,c,2 if 2 <= t <= 3 else 1)
        else:
            dot(x,y,c if t in (6,7,22,23) else "48769d")

    def orb(cx, cy, r, colors, crescent=False):
        # Quantize a lit hemisphere with a cool lower rim and a specular glint.
        for y in range(-r, r+1):
            for x in range(-r, r+1):
                d=x*x+y*y
                if d > r*r+r//2:
                    continue
                if crescent and (x-r*.52)**2+(y+r*.41)**2 < r*r*.82:
                    continue
                z=sqrt(max(0,r*r-d))
                light=(-.44*x-.69*y+.57*z)/r
                band=max(0,min(7,int(3.2+4*light)))
                if d >= (r-.6)**2:
                    band=6 if x+y<0 else 0
                if crescent and (x-r*.52)**2+(y+r*.41)**2 < r*r*.98:
                    band=3
                dot(cx+x,cy+y,colors[band])

    for x,y in ((3,13),(9,4),(42,8),(36,29),(6,26),(45,21),(15,30)):
        dot(x,y,"48769d")
    glint(6,18,"62d9f2",0)
    glint(40,5,"ffca5c",8)
    glint(41,25,"7ea8f2",16)
    if kind in ("sun","moon","fair","night"):
        small=kind in ("fair","night")
        cx,cy,r=(30,12,7) if small else (23,16,10)
        if kind in ("moon","night"):
            cy += round(1.5*sin(phase))
            if 9 <= frame <= 21:
                # A little meteor behind the moon with a tapering tail.
                for j,c in enumerate(("ffffff","b0dff5","5894d6","366ab4","284486")):
                    u=frame-9-j
                    if 0 <= u <= 8:
                        dot(24-2*u,2+u,c)
            orb(cx,cy,r+2,ICE,True)
            star(cx+6,cy-5,"ffe38a",2 if cos(phase*2)>.1 else 1)
            glint(cx+11,cy,"98eaff",11)
            glint(cx-12,cy-7,"a0aafa",4)
        else:
            for k in range(8):
                a=k*pi/4+phase/4
                for d in range(r+2,r+6-int(sin(phase*2+k*pi/2)>.65)):
                    x,y=cx+round(cos(a)*d),cy+round(sin(a)*d)
                    for dx,dy,idx in ((0,1,1),(1,0,2),(-1,0,4),(0,-1,5),(0,0,6)):
                        dot(x+dx,y+dy,SUN[idx])
            orb(cx,cy,r,SUN)
            star(cx-4+round(2*sin(phase)),cy-4,"fffcc9",int(cos(2*phase) > -.5))
    if kind not in ("sun","moon"):
        y = 24 if kind in ("fair","night") else 20 if kind=="cloud" else 15
        x = 21 if kind in ("fair","night") else 24
        x += round(2.4*sin(phase))
        y += round(.9*sin(phase*2))
        palette = DARK if kind in ("storm","rain") else ICE
        orb(x+9,y-1,6,palette)
        orb(x+1,y-4,8,palette)
        orb(x-8,y-1,6,palette)
        parallax=round(1.1*sin(phase*2))
        orb(x-2+parallax,y,6,palette)
        orb(x+5+parallax,y+1,5,palette)
        for j in range(2,7):
            for i in range(-11+j//2,12-j//2):
                if j>=4 or grid[y+j][i+x] is None:
                    dot(i+x,j+y,palette[6-j])
    if kind in ("rain","storm"):
        for i,origin in enumerate((13,19,25,31,37)):
            if kind=="storm" and 19<origin<31:
                continue
            head=(frame*2+i*7+4)%16
            for j in range(5):
                d=head-j
                if 0 <= d < 11:
                    x=origin-d//3
                    dot(x,22+d,("c1ffff","6de5ff","5dcbff","287ee8","366ab4")[j])
                    if j in (1,2):
                        dot(x+1,22+d,"287ee8")
    if kind=="storm":
        # One localized bolt every cycle. No whole-screen flashes.
        t=(frame+4)%FRAMES
        for j,(a,b) in enumerate(((23,29),(22,28),(21,27),(20,26),(19,25),(18,29),(18,28),
                                   (23,27),(22,26),(22,25),(21,24),(21,23),(20,22),(20,21))):
            if j>=5*(t+1) or t>17:
                continue
            for x in range(a,b+1):
                shade=1 if x==b else 6 if x==a else 4
                dot(x,19+j,SUN[shade] if t<10 else DARK[max(0,shade-(t-10))])
    if kind=="fog":
        for x,y,w in ((9,23,22),(33,23,6),(13,26,24),(7,29,8),(18,29,12)):
            x+=round(4*sin(phase+(y-23)*.7))
            for i in range(w):
                dot(x+i,y,ICE[4])
                dot(x+i,y+1,ICE[1])
    if kind=="snow":
        for i,x in enumerate((11,18,24,31,37)):
            d=(frame//2+5*i+3)%12
            x+=round(1.6*sin(2*phase+i))
            star(x,22+d,"80cfff",min(2,d,11-d))
    return grid


def changes(before, after):
    """Emit changed spans, including erasures. No framebuffer on the microcontroller."""
    for y,row in enumerate(after):
        start=0
        for color,g in groupby(row):
            end=start+len(list(g))
            x=start
            while x<end and before[y][x]==color:
                x+=1
            if x<end:
                right=end
                while before[y][right-1]==color:
                    right-=1
                yield x,y,right-x,color
            start=end


def animation(kind):
    # Entry zero is a full initial picture. Entries 1..FRAMES include
    # the transition back to zero, so no clearing is needed at the seam.
    previous=[[None]*48 for _ in range(34)]
    for i in range(FRAMES+1):
        picture=sprite(kind,i)
        yield list(changes(previous,picture))
        previous=picture


def runs(kind):
    return iter(next(animation(kind)))


def generate():
    lines=["// Generated by scripts/weather_art.py", "#pragma once", "namespace cube {"]
    palette=[None]
    offsets=[0]
    data=[]
    for kind in NAMES:
        for spans in animation(kind):
            for x,y,n,c in spans:
                if c not in palette:
                    palette.append(c)
                data += [x,y,n,palette.index(c)]
            offsets.append(len(data)//4)
    assert len(palette)<256 and offsets[-1]<65536
    lines.append(f"constexpr unsigned artFrames = {FRAMES}, artFrameMs = {FRAME_MS};")
    lines.append("static const uint16_t artOffsets[] PROGMEM = {"+",".join(map(str,offsets))+"};")
    def rgb(c):
        n=int(c or "0",16)
        return hex(((n>>8)&0xf800)|((n>>5)&0x7e0)|((n>>3)&31))
    lines.append("static const uint16_t artPalette[] PROGMEM = {"+",".join(map(rgb,palette))+"};")
    lines.append("static const uint8_t artRuns[] PROGMEM = {")
    for i in range(0,len(data),32):
        lines.append(",".join(map(str,data[i:i+32]))+",")
    return "\n".join(lines+["};", "} // namespace cube", ""])


if __name__=="__main__":
    dest=Path(sys.argv[1])/"WeatherArt.h"
    data=generate()
    if not dest.exists() or dest.read_text()!=data:
        dest.write_text(data)
