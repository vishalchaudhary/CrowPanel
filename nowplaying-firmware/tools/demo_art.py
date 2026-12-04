# Draws two original demo artworks (a ferry at dusk, an aurora over snow) for the
# showcase screenshots, so the site never shows someone else's poster art.
#   python3 tools/demo_art.py OUTDIR   -> OUTDIR/ferry.rgb (400x600), aurora.rgb (600x338)
import math, random, sys
from PIL import Image, ImageDraw, ImageFilter
OUT=sys.argv[1] if len(sys.argv)>1 else "."
random.seed(7)
def lerp(a,b,t): return tuple(int(a[i]+(b[i]-a[i])*t) for i in range(3))
def grad(w,h,stops):
    im=Image.new("RGB",(w,h)); px=im.load()
    for y in range(h):
        t=y/(h-1)
        for i in range(len(stops)-1):
            if stops[i][0]<=t<=stops[i+1][0]:
                u=(t-stops[i][0])/(stops[i+1][0]-stops[i][0]); c=lerp(stops[i][1],stops[i+1][1],u);break
        for x in range(w): px[x,y]=c
    return im
def ridge(d,w,h,base,amp,col,seed,rough=0.5):
    random.seed(seed); pts=[]; n=64
    vals=[0]*(n+1)
    step=n; vals[0]=random.uniform(-1,1); vals[n]=random.uniform(-1,1); a=1
    while step>1:
        for i in range(step//2,n,step):
            vals[i]=(vals[i-step//2]+vals[i+step//2])/2+random.uniform(-a,a)
        step//=2; a*=rough
    for i in range(n+1): pts.append((i*w/n, base-vals[i]*amp))
    d.polygon(pts+[(w,h),(0,h)],fill=col)
# 1 portrait: dusk ferry
w,h=400,600
im=grad(w,h,[(0,(28,20,58)),(0.38,(196,74,92)),(0.55,(250,176,98)),(0.56,(40,30,60)),(1,(12,14,30))])
d=ImageDraw.Draw(im)
d.ellipse((140,250,260,370),fill=(255,214,140))
ridge(d,w,h,300,40,(120,48,88),3); ridge(d,w,h,318,30,(74,32,70),5)
water=grad(w,h-336,[(0,(70,36,70)),(1,(10,12,28))]); im.paste(water,(0,336))
d=ImageDraw.Draw(im)
for i in range(60):
    y=340+i*4+random.randint(0,3); ln=random.randint(10,70)*(1-i/80); cx=200+random.randint(-30,30)
    d.line((cx-ln,y,cx+ln,y),fill=(255,190,120) if i<35 else (170,110,110),width=2)
# ferry silhouette
d.polygon([(70,420),(300,420),(285,445),(90,445)],fill=(8,8,18))
d.rectangle((120,392,250,420),fill=(8,8,18)); d.rectangle((150,372,215,392),fill=(8,8,18)); d.rectangle((190,350,202,372),fill=(8,8,18))
for x in range(130,245,14): d.rectangle((x,402,x+7,409),fill=(255,200,110))
im=im.filter(ImageFilter.GaussianBlur(0.6))
im.save(OUT+"/ferry.png"); open(OUT+"/ferry.rgb","wb").write(im.tobytes())
# 2 wide: aurora over snowfield
w,h=600,338
im=grad(w,h,[(0,(6,16,36)),(0.6,(14,52,72)),(1,(200,220,230))])
au=Image.new("RGB",(w,h),(0,0,0)); da=ImageDraw.Draw(au)
for k in range(5):
    random.seed(20+k); ph=random.uniform(0,6); col=[(60,240,170),(40,200,210),(150,90,230),(60,240,170),(90,250,200)][k]
    for x in range(w):
        y=90+40*math.sin(x/90+ph)+15*math.sin(x/31+ph*2)+k*8
        da.line((x,y-60,x,y+10),fill=col)
au=au.filter(ImageFilter.GaussianBlur(14))
im=Image.blend(im,Image.composite(au,im,au.convert("L").point(lambda v:min(255,v*1.2))),0.85)
d=ImageDraw.Draw(im)
ridge(d,w,h,230,40,(30,44,66),11,0.55); ridge(d,w,h,260,22,(170,190,205),13,0.5); ridge(d,w,h,290,10,(225,235,240),17,0.45)
random.seed(1)
for i in range(120): x,y=random.randint(0,w),random.randint(0,120); d.point((x,y),fill=(230,240,255))
# cabin light
d.rectangle((420,262,452,282),fill=(20,24,36)); d.polygon([(414,264),(436,248),(458,264)],fill=(20,24,36)); d.rectangle((428,268,436,276),fill=(255,196,110))
im=im.filter(ImageFilter.GaussianBlur(0.5))
im.save(OUT+"/aurora.png"); open(OUT+"/aurora.rgb","wb").write(im.tobytes())
