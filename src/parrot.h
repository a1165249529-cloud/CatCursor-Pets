#pragma once
#include "bird_motion.h"
#include <cmath>
#include <algorithm>
#include <cstring>

namespace cat {


// Values are in model coordinates, shared between the animated sprite, menu
// icon and previews. The crown and feather markings turn with each surface.
struct Plumage {
    unsigned head, back, chest, toes;
    unsigned billLight, billMain, billLow;
    unsigned primaries[3], coverts[3], tail[3];
    double headWidth, headHeight, billWidth, bodyWidth, tailLength, tailFan;
};

inline constexpr Plumage budgieColors = {
    0xF7FBF9,0x40B2DE,0x7DD8F3,0xD88D86,
    0xFFD378,0xE6A24B,0xBD7037,
    {0x253756,0x486B95,0xE7F2F6},{0x2D4059,0xDFEEF4,0xF6FAF8},{0x165EAD,0x2497D1,0x3CB9DA},
    25.6,26.6,.70,22.8,84,4.6
};
inline constexpr Plumage cockatielColors = {
    0xFFDF56,0x737A8B,0xA7AFC0,0xDD9581,
    0xE7C097,0xB0876B,0x735766,
    {0x444B61,0x636B7C,0x888E9E},{0x60677A,0xFCFAEF,0x878EA0},{0x444D63,0x60697E,0x969BAB},
    25.4,25.6,.79,22.9,91,4.9
};
inline constexpr Plumage lovebirdColors = {
    0x6EC14E,0x56B74E,0xADE35C,0xE78A5B,
    0xFFF2CC,0xFFD39C,0xB87750,
    {0x174C6B,0x217B76,0x2C9A67},{0x22985F,0x41B753,0x74CE4C},{0x1969A1,0x2A91C6,0x34A096},
    28.8,27.5,.91,26.4,48,7.4
};

inline const Plumage& plumageFor(BirdKind kind) {
    switch(kind) {
        case BirdKind::Cockatiel: return cockatielColors;
        case BirdKind::Lovebird: return lovebirdColors;
        default: return budgieColors;
    }
}

// Camera space is right, up, toward the viewer. A single depth buffer resolves
// the frontmost surface (including feather overlap) at each subpixel. Only the
// small projected bounds of the moving model are rasterised.
class ParrotRig {
    struct V {
        double x=0, y=0, z=0;
        V operator+(V a) const { return {x+a.x,y+a.y,z+a.z}; }
        V operator-(V a) const { return {x-a.x,y-a.y,z-a.z}; }
        V operator*(double s) const { return {x*s,y*s,z*s}; }
    };
    struct Frame {
        V x{1,0,0}, y{0,1,0}, z{0,0,1};
        V v(double i,double j,double k) const {return x*i+y*j+z*k;}
        Frame yaw(double a) const {
            const double s=std::sin(a),c=std::cos(a);
            return {x*c-z*s,y,z*c+x*s};
        }
        Frame pitch(double a) const {
            const double s=std::sin(a),c=std::cos(a);
            return {x,y*c+z*s,z*c-y*s};
        }
        Frame roll(double a) const {
            const double s=std::sin(a),c=std::cos(a);
            return {x*c+y*s,y*c-x*s,z};
        }
    };
    struct Sample { float depth=-1000; unsigned color=0; };
    enum class Mat { Feather, Skull, Breast, Beak, Claw, Cover };
    static double dot(V a,V b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
    static V cross(V a,V b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
    static V unit(V a) { return a*(1./std::sqrt(std::max(1e-12,dot(a,a)))); }
    static double sq(double a) { return a*a; }
    static double sat(double a) { return std::clamp(a,0.,1.); }
    static double smooth(double v) { v=sat(v);return v*v*(3-2*v); }
    static V rgb(unsigned col) {return {double(col>>16&255),double(col>>8&255),double(col&255)};}
    static V mix(V a,V b,double t) {return a+(b-a)*t;}
    static unsigned pack(V a) {
        auto ch=[](double v) {return unsigned(std::clamp(v+.5,0.,255.));};
        return 0xFF000000u|(ch(a.x)<<16)|(ch(a.y)<<8)|ch(a.z);
    }
    static constexpr unsigned sticker=0xFFF6F6F3;
    std::vector<Sample> buffer;
    int w=0,h=0,ss=0,x0=0,y0=0;
    double cx=0,cy=0,zoom=0;
    int low=0,high=0,left=0,right=0;
    BirdPose pose;
    BirdKind kind = BirdKind::Budgie;
    const Plumage* plumage = &budgieColors;
    V billTip, skullCenter;
    std::vector<float> shadeMask;
    int shadeW=0,shadeH=0,shadeX=0,shadeY=0;
    double groundX=0,groundY=0,groundScale=0,groundAlpha=0;

    bool begin(Canvas2D& c,double x,double y,double scale,bool icon) {
        if (!c.pixels() || scale<=0) return false;
        double px,py;
        c.toDevice(x,y,px,py);
        const double k=scale*c.getTransformScale();
        ss=k<.55?3:(k<2.5?2:1);
        const int span=int(std::ceil(105*k))+3;
        x0=std::max(0,int(std::floor(px))-span);
        y0=std::max(0,int(std::floor(py-140*k))-3);
        w=(std::min(c.width(),int(std::ceil(px))+span)-x0)*ss;
        h=(std::min(c.height(),int(std::ceil(py+(icon?55:78)*k))+3)-y0)*ss;
        if(w<=0||h<=0)return false;
        cx=(px-x0)*ss-.5; cy=(py-y0)*ss-.5; zoom=k*ss;
        buffer.assign(size_t(w)*h,Sample{});
        low=h; high=-1; left=w; right=-1;
        return true;
    }

    // Use the same 22-degree camera, light direction and height falloff as
    // CatRig. Keep this ground plane separate from the sticker depth buffer:
    // it can reach beyond a feather tip, but never grows a white outline.
    void beginShadow(Canvas2D& c) {
        const double k=zoom/ss;
        const double x=x0+(cx+.5)/ss, y=y0+(cy+.5)/ss;
        const int pad=int(std::ceil(127*k))+1;
        const int rise=int(std::ceil(127*k*CatRig::SE))+1;
        shadeX=std::max(0,int(std::floor(x))-pad);
        shadeY=std::max(0,int(std::floor(y))-rise);
        shadeW=std::max(0,std::min(c.width(),int(std::ceil(x))+pad)-shadeX);
        shadeH=std::max(0,std::min(c.height(),int(std::ceil(y))+rise)-shadeY);
        groundScale=k;
        groundX=x-shadeX-.5; groundY=y-shadeY-.5;
        groundAlpha=41./(1.+.035*std::max(0.,pose.lift));
        shadeMask.assign(size_t(shadeW)*shadeH,0.f);
    }

    // Project each animated ellipsoid onto the floor, retaining its orientation
    // and eccentricity. The two rows below map its local axes into ground X,Z.
    void castShadow(V center,const Frame& f,V radii,bool claw=false) {
        if (!shadeW || !shadeH) return;
        constexpr double S=CatRig::SE, C=CatRig::CE;
        const double height=std::max(0.,C*center.y+S*center.z);
        const double fall=std::exp(-height/34.), offset=34.*(1.-fall);
        const double x=groundX+groundScale*(center.x+.34*offset);
        const double y=groundY+groundScale*S*(C*center.z-S*center.y+.13*offset);
        const V lightX{1,.34*fall*C,.34*fall*S};
        const V lightZ{0,.13*fall*C-S,.13*fall*S+C};
        auto project=[&](V v)->V {
            return {dot(v,f.x)*radii.x,dot(v,f.y)*radii.y,dot(v,f.z)*radii.z};
        };
        const V rowX=project(lightX), rowZ=project(lightZ);
        const double xx=dot(rowX,rowX), zz=dot(rowZ,rowZ), xz=dot(rowX,rowZ);
        // The penumbra broadens with height. Include a pixel footprint at
        // small scales so even a slender moving tail has stable coverage.
        const double sigma=1.24+.078*height;
        const double vx=sigma*sigma+sq(.29/groundScale);
        const double vz=sigma*sigma+sq(.29/(groundScale*S));
        const double det=(xx+vx)*(zz+vz)-xz*xz;
        const double invXX=(zz+vz)/det, invXZ=-xz/det, invZZ=(xx+vx)/det;
        // Grow both principal radii by the same distance in blur units.
        // sqrt(M) = (M + sqrt(det M) I) / sqrt(trace M + 2 sqrt(det M)).
        // Scaling both axes by a percentage instead gives very long streaks
        // beyond a narrow feather's tip.
        constexpr double edge=2.35;
        const double root=std::sqrt(det/(vx*vz));
        const double expand=2*edge/std::sqrt(xx/vx+zz/vz+2.+2*root);
        const double bias=edge*edge+expand*root;
        const double outerXX=(1+expand)*(xx+vx)+bias*vx;
        const double outerZZ=(1+expand)*(zz+vz)+bias*vz;
        const double outerXZ=(1+expand)*xz;
        const double outerDet=outerXX*outerZZ-outerXZ*outerXZ;
        const double ox=outerZZ/outerDet, oz=outerXX/outerDet, crossTerm=-2*outerXZ/outerDet;
        const double width=std::sqrt(outerXX), depth=std::sqrt(outerZZ);
        const int l=std::max(0,int(std::ceil(x-width*groundScale)));
        const int r=std::min(shadeW-1,int(std::floor(x+width*groundScale)));
        const int t=std::max(0,int(std::ceil(y-depth*groundScale*S)));
        const int b=std::min(shadeH-1,int(std::floor(y+depth*groundScale*S)));
        const double contact=claw ? 1.+.6*std::exp(-height/7.) : 1.;
        const double peak=groundAlpha*contact*std::sqrt(std::max(0.,xx*zz-xz*xz)/det);
        const double dx=1./groundScale;
        for(int j=t;j<=b;++j) {
            const double z=(j-y)*dx/S;
            float* line=shadeMask.data()+j*shadeW;
            double u=(l-x)*dx;
            for(int i=l;i<=r;++i,u+=dx) {
                if(line[i]>=peak) continue;
                const double outside=ox*u*u+crossTerm*z*u+oz*z*z;
                if(outside>=1.)continue;
                const double core=invXX*u*u+2*invXZ*z*u+invZZ*z*z;
                const double coverage=smooth((1.-outside)/(1.-outside+core-outside));
                // Union, not addition: overlapping plumes cast one shadow.
                line[i]=std::max(line[i],float(peak*coverage));
            }
        }
    }

    void paintShadow(Canvas2D& c) const {
        if(!shadeW || !shadeH) return;
        c.markRows(shadeY,shadeY+shadeH-1);
        for(int j=0;j<shadeH;++j) {
            auto* dst=c.pixels()+(shadeY+j)*c.width()+shadeX;
            const auto* src=shadeMask.data()+j*shadeW;
            for(int i=0;i<shadeW;++i) {
                const unsigned a=unsigned(src[i]*c.globalAlpha()+.5);
                if(!a) continue;
                const unsigned back=dst[i];
                auto over=[&](int k){return (((back>>k)&255)*(255-a)+127)/255;};
                dst[i]=((a+over(24))<<24)|(over(16)<<16)|(over(8)<<8)|over(0);
            }
        }
    }

    // Eye markings are attached to the curved skull in its own coordinates.
    // From the side the far eye disappears behind the brow; at the back
    // the crown and the nape remain visible without an orientation switch.
    V faceColor(V uv) const {
        // The cat's palette is painted in broad, flat regions. Keep the same
        // depth/foreshortening for the bird, with markings fixed to the skull.
        const double u=std::abs(uv.x);
        const double a=.798*u-.602*uv.z;
        const double d=uv.y-.118;
        V col=rgb(plumage->head);
        double eyeWidth=.29;
        if (kind==BirdKind::Budgie) {
            // Wavy dark bars on a white nape run around the skull, stopping
            // at the clear white forehead. A violet cheek and throat spots
            // remain readable even in the smallest size.
            if (uv.z<.29-.18*uv.y && uv.y<.95) {
                const double wave=uv.y+.32*uv.z+.075*std::sin(13*u+uv.z*3);
                if (std::cos(wave*18.)>.30) col=rgb(0x2B3E54);
                else if(uv.y<-.45)col=rgb(0xB3E3F2);
            }
            if(uv.z>.21) {
                if(sq((a-.205)/.205)+sq((uv.y+.27-.28*a)/.139)<1.)col=rgb(0x5654B0);
                if(sq(a+.04)+sq(uv.y+.48)<.0095 ||
                   sq(a-.21)+sq(uv.y+.45)<.0070)col=rgb(0x263A4D);
            }
        } else if (kind==BirdKind::Cockatiel) {
            if(uv.z < -.27-.45*uv.y) col=rgb(0x9194A0);
            if(uv.z>.36 && uv.y<.73) col=rgb(0xFFEA7F);
            if(uv.z>.04 && sq((a-.325)/.33)+sq((uv.y+.223)/.307)<1.) col=rgb(0xFF782D);
            eyeWidth=.262;
        } else {
            // Peach-faced lovebird, with a warm red brow and soft bib.
            if(uv.z>.16+.33*uv.y*uv.y-.18*uv.y) {
                col=rgb(uv.y>.48-.18*u ? 0xF95B46 : (uv.y<-.48 ? 0xFFB06A : 0xFF8562));
            }
            eyeWidth=.319;
        }
        if(uv.z<.12)return col;
        if(pose.spiral>.02) {
            // The coiled pupil is painted in head coordinates, so it rolls
            // with the skull, foreshortens on a turn and vanishes at the back.
            const double k=eyeWidth*(1.+.29*pose.spiral);
            const double ex=a/k, ey=d/(k*1.03);
            const double r=std::sqrt(ex*ex+ey*ey);
            if(r<=1.) {
                const double swirl=TAU*1.44*r-std::atan2(ey,ex)-pose.eyeAngle;
                const bool ink=r<.148 || r>.89 || (r<.831 && std::cos(swirl)>.12);
                return rgb(ink ? 0x252240 : 0xFFF8DF);
            }
        }
        if(pose.joy>.38 && std::abs(a)<eyeWidth && std::abs(d)<.33) {
            // Crescent eyes and a little extra cheek colour on the upbeats.
            const double u=a/eyeWidth;
            if(std::abs(d-(.103-.179*u*u)) < .068+.012*pose.joy && std::abs(u)<.87)
                return rgb(0x232638);
            return col;
        }
        if(pose.cheek>0 && sq((a-.115)/.225)+sq((uv.y+.258)/.107)<1.)
            col=mix(col,rgb(0xFF8365),pose.cheek*.78);
        if(sq(a/eyeWidth)+sq(d/(eyeWidth*1.06))<1.) {
            if (pose.blink<.85) col=rgb(kind==BirdKind::Budgie?0xDBEDF3:0xFFF8DC);
            const double ex=(a+.014)*(uv.x<0?-1.:1.);
            const double ey=d+.004+(.068-.068*sq(ex/.215))*pose.blink;
            const double eyeH=.238*(1-pose.blink)+.049*pose.blink;
            if(sq(ex/.215)+sq(ey/eyeH)<1.) {
                col=rgb(0x1B2729);
                if(pose.blink<.7 && sq(ex+.062)+sq((ey/eyeH-.31)*.22)<.0045)
                    col=rgb(0xFFFFF7);
            }
        }
        return col;
    }

    unsigned shade(Mat m,V col,V uv,V normal) const {
        // One narrow rim, no glossy highlights or diffuse sphere lighting.
        switch (m) {
            case Mat::Skull: col=faceColor(uv); break;
            case Mat::Breast:
                col=rgb(uv.z>.52+.10*uv.y ? plumage->chest : plumage->back);
                if(kind==BirdKind::Lovebird && uv.z>.68 && uv.y>.17) col=rgb(0xFFD368);
                break;
            case Mat::Beak:
                col=rgb(col.x>228 ? (col.y>103 ? plumage->billLight : plumage->billMain) : plumage->billLow);
                break;
            case Mat::Claw: col=rgb(plumage->toes); break;
            case Mat::Cover:
                if(kind==BirdKind::Budgie) {
                    const double arc=uv.z+.46*sq(uv.x);
                    col=rgb((arc>.32 && arc<.71) || (arc<-.11 && arc>-.49) ? 0x273B56:0xEAF5F6);
                }
                break;
            default: break;
        }
        if(normal.z<.25 && normal.y<-.15) col=col*.94;
        return pack(col);
    }

    // Intersect an orthographic camera ray with an arbitrarily oriented
    // ellipsoid. The inverse axes also give the exact surface normal.
    void egg(V center,const Frame& f,V radii,unsigned tint,Mat m=Mat::Feather) {
        castShadow(center,f,radii,m==Mat::Claw);
        const double rx=std::sqrt(sq(f.x.x*radii.x)+sq(f.y.x*radii.y)+sq(f.z.x*radii.z));
        const double ry=std::sqrt(sq(f.x.y*radii.x)+sq(f.y.y*radii.y)+sq(f.z.y*radii.z));
        const double xC=cx+zoom*center.x, yC=cy-zoom*center.y;
        const int l=std::max(0,int(std::floor(xC-zoom*rx)));
        const int r=std::min(w-1,int(std::ceil(xC+zoom*rx)));
        const int t=std::max(0,int(std::floor(yC-zoom*ry)));
        const int b=std::min(h-1,int(std::ceil(yC+zoom*ry)));
        if (l>r||t>b) return;
        left=std::min(left,l); right=std::max(right,r); low=std::min(low,t); high=std::max(high,b);
        const V a=f.x*(1/radii.x), d=f.y*(1/radii.y), e=f.z*(1/radii.z);
        const V X{a.x,d.x,e.x},Y{a.y,d.y,e.y},Z{a.z,d.z,e.z};
        const double invZ=1/dot(Z,Z), radius=std::sqrt(invZ);
        const double dX=-dot(X,Z)*invZ, dY=-dot(Y,Z)*invZ;
        const V slopeX=X+Z*dX, slopeY=Y+Z*dY;
        const V step=slopeX*(1/zoom), color=rgb(tint);
        for (int row=t;row<=b;++row) {
            const double v=(yC-row)/zoom;
            const double u=(l-xC)/zoom;
            V mid=slopeX*u+slopeY*v;
            double dep=center.z+dY*v+dX*u;
            Sample* p=buffer.data()+row*w+l;
            for(int i=l;i<=r;++i,++p,mid=mid+step,dep+=dX/zoom) {
                const double hit=1-dot(mid,mid);
                if(hit<=0)continue;
                const double front=radius*std::sqrt(hit);
                const double depth=dep+front;
                if(depth<=p->depth)continue;
                const V uv=mid+Z*front;
                const V n=unit({dot(X,uv),dot(Y,uv),front/invZ});
                p->depth=float(depth); p->color=shade(m,color,uv,n);
            }
        }
    }

    // Build a local orthonormal frame for a long feather or a toe.
    void plume(V start,V end,V broad,double width,double thickness,unsigned tint,Mat m=Mat::Feather) {
        V axis=unit(end-start);
        V narrow=unit(cross(axis,broad));
        if(dot(narrow,narrow)<.5)narrow=unit(cross(axis,{1,0,0}));
        const Frame f{unit(cross(narrow,axis)),narrow,axis};
        egg((start+end)*.5,f,{width,thickness,.5*std::sqrt(dot(end-start,end-start))},tint,m);
    }

    // Build the sticker once from the united visible silhouette. The interior
    // of the wings and the occluded side of the head never get a white seam.
    void composite(Canvas2D& c) {
        if (high<low) return;
        const int edge=std::max(1,int(std::lround(2.85*zoom)));
        const int top=std::max(0,low-edge)/ss, bottom=std::min(h-1,high+edge)/ss;
        const int xMin=std::max(0,left-edge)/ss,xMax=std::min(w-1,right+edge)/ss;
        for(int y=low;y<=high;++y) {
            const Sample* row=buffer.data()+y*w;
            int x=left;
            while(x<=right) {
                if(row[x].depth < -500){++x;continue;}
                const int start=x;
                while(x<=right && row[x].depth>=-500)++x;
                for(int k=std::max(-edge,-y);k<=std::min(edge,h-1-y);++k) {
                    const int rad=int(std::sqrt(double(edge*edge-k*k))+.5);
                    Sample* p=buffer.data()+(y+k)*w;
                    for(int i=std::max(0,start-rad);i<std::min(w,x+rad);++i) {
                        if(!p[i].color)p[i].color=sticker;
                    }
                }
            }
        }
        c.markRows(y0+top,y0+bottom);
        const unsigned count=ss*ss;
        for(int y=top;y<=bottom;++y) {
            auto* dst=c.pixels()+(y0+y)*c.width()+x0;
            for(int x=xMin;x<=xMax;++x) {
                unsigned a=0,r=0,g=0,b=0;
                for(int j=0;j<ss;++j) {
                    const Sample* p=buffer.data()+(y*ss+j)*w+x*ss;
                    for(int i=0;i<ss;++i) {
                        const unsigned v=p[i].color;
                        a+=v>>24; r+=(v>>16)&255; g+=(v>>8)&255; b+=v&255;
                    }
                }
                if(!a)continue;
                const unsigned back=dst[x],rem=count-a/255;
                auto mean=[&](unsigned v,int k){return (v+((back>>k)&255)*rem+count/2)/count;};
                dst[x]=(mean(a,24)<<24)|(mean(r,16)<<16)|(mean(g,8)<<8)|mean(b,0);
            }
        }
    }

    // The bill has a wide, arched base and a narrow, overhanging tip.
    // Closed elliptical rings are swept through a curved profile. Lighting
    // uses interpolated surface normals, with the same depth test as the face.
    struct Vertex {V pos, normal, color;};
    void triangle(const Vertex& a,const Vertex& b,const Vertex& d) {
        const V u=b.pos-a.pos, v=d.pos-a.pos;
        const double area=u.x*v.y-u.y*v.x;
        if(std::abs(area)<1.e-6) return;
        const int l=std::max(0,int(std::ceil(std::min({a.pos.x,b.pos.x,d.pos.x}))));
        const int r=std::min(w-1,int(std::floor(std::max({a.pos.x,b.pos.x,d.pos.x}))));
        const int t=std::max(0,int(std::ceil(std::min({a.pos.y,b.pos.y,d.pos.y}))));
        const int bot=std::min(h-1,int(std::floor(std::max({a.pos.y,b.pos.y,d.pos.y}))));
        if(l>r || t>bot)return;
        left=std::min(left,l);right=std::max(right,r);low=std::min(low,t);high=std::max(high,bot);
        for(int y=t;y<=bot;y++) for(int x=l;x<=r;x++) {
            const double px=x-a.pos.x,py=y-a.pos.y;
            const double s=(px*v.y-py*v.x)/area,e=(py*u.x-px*u.y)/area;
            if(s<-.00001||e<-.00001||s+e>1.00001)continue;
            auto& sample=buffer[y*w+x];
            const double depth=a.pos.z+u.z*s+v.z*e;
            if(depth<=sample.depth)continue;
            const V n=unit(a.normal*(1-s-e)+b.normal*s+d.normal*e);
            const V color=a.color*(1-s-e)+b.color*s+d.color*e;
            sample.depth=float(depth);
            sample.color=shade(Mat::Beak,color,{},n);
        }
    }

    // Scale the entire head assembly together, including the cere, crest,
    // and moving lower mandible. The standalone tray portrait stays full size.
    static constexpr double headScale=.84;
    static V tipVector(const Frame& frame) { return frame.v(0,-16.8,36.7); }
    void upperBill(V center,const Frame& f,double size) {
        // Two overlapping lobes track the arched upper bill and hooked tip.
        castShadow(center+f.v(0,-1,28)*size,f,V{11.5*plumage->billWidth,8,11.6}*size);
        castShadow(center+f.v(0,-10,35)*size,f.pitch(-.38),V{5.4*plumage->billWidth,7,4.3}*size);
        struct Ring {double y,z,rx,rz; unsigned col;};
        constexpr Ring profile[]={
            {7.2,23.4,.02,.02,0xFFB444},{6.6,24.1,5.7,5.4,0xFFA332},
            {5.0,25.0,8.5,8.7,0xFF8426},{2.2,26.2,10.8,10.8,0xFF6724},
            {-.6,27.3,11.5,11.6,0xFA511F},{-3.2,28.6,11.1,11.0,0xEE4021},
            {-5.7,30.6,9.8,9.6,0xEA381F},{-7.9,33.7,7.6,6.6,0xED391C},
            {-10.5,35.9,5.1,4.0,0xE93418},{-13.6,36.9,2.65,2.05,0xD4311B},
            {-16.8,36.7,.01,.01,0xB1251B}
        };
        const int n=std::size(profile);
        constexpr int segments=24;
        std::array<Vertex,segments> prev,cur;
        for(int i=0;i<n;i++) {
            const auto& ring=profile[i];
            const auto& before=profile[std::max(i-1,0)];
            const auto& after=profile[std::min(i+1,n-1)];
            for(int k=0;k<segments;k++) {
                const double angle=k*TAU/segments;
                const double s=std::sin(angle),c=std::cos(angle);
                const double width=plumage->billWidth;
                const V p=center+f.v(width*ring.rx*s,ring.y,ring.z+ring.rz*c)*size;
                const V along=f.v(width*(after.rx-before.rx)*s, after.y-before.y,
                                   after.z-before.z+(after.rz-before.rz)*c);
                const V across=f.v(width*ring.rx*c,0,-ring.rz*s);
                cur[k]={{cx+p.x*zoom,cy-p.y*zoom,p.z},unit(cross(along,across)),rgb(ring.col)};
            }
            if(i) for(int k=0;k<segments;k++) {
                const int next=(k+1)%segments;
                triangle(prev[k],cur[k],cur[next]);
                triangle(prev[k],cur[next],prev[next]);
            }
            prev=cur;
        }
        billTip=center+tipVector(f)*size;
    }

    void head(V center, const Frame& f,double size) {
        egg(center,f,V{plumage->headWidth,plumage->headHeight,26.4}*size,plumage->head,Mat::Skull);
        auto local=[&](double x,double y,double z) {return center+f.v(x,y,z)*size;};
        if (kind==BirdKind::Cockatiel) {
            // Raked, tapered crest. The three shafts fan backwards on the
            // downstroke and flatten against the head when the bird dozes.
            const double rake=pose.crest+pose.nap*.68+.18*pose.flying+.09*pose.beat*pose.flying
                              +.26*pose.peck-.045*pose.breath;
            for(int i=-1;i<=1;++i) {
                const int outer=std::abs(i);
                const V base=local(3*i,20,9-4*outer);
                const Frame shaft=f.pitch(-.58-rake-.17*outer);
                const V mid=base+shaft.v(i*5,18-4*outer,0)*size;
                const V tip=mid+shaft.v(i*3,15-5*outer,-7)*size;
                const unsigned gold=i==0?0xFFDC36:0xF9C631;
                plume(base-shaft.y*(3*size),mid+shaft.y*(4*size),f.x,4.3*size,3.8*size,gold);
                plume(mid-shaft.y*(6*size),tip,f.x,2.8*size,2.25*size,gold);
            }
        }
        const double open=pose.beak;
        egg(local(0,-9.7-3.7*open,26.5),f.pitch(.25+.40*open),
            V{8.2*plumage->billWidth,5.2,8.3}*size,0xD04120,Mat::Beak);
        egg(local(0,-7.6-2*open,28),f.pitch(.14+.22*open),
            V{8.7*plumage->billWidth,1.8+open*1.9,7.7}*size,0x702119);
        upperBill(center,f.pitch(-.095*open),size);
        if(kind==BirdKind::Budgie) {
            egg(local(0,5.0,26.2),f,V{8.5,4.6,5.9}*size,0x739EE3);
            for(int i:{-1,1}) egg(local(i*3.5,5.7,31.35),f,V{1.3,1.1,.86}*size,0x294776);
        }
    }

    void wing(V root,const Frame& f,double side) {
        const double a=sat(pose.flying+pose.spread+side*pose.wingBias);
        const double beat=std::clamp(pose.beat+pose.wingLift+side*pose.wingTwist,-1.,1.);
        const double lag=pose.sweep+side*pose.wingBias;
        // Fold the elbow alongside the ribs at rest. In flight the wrist
        // leads the primaries and the tips lag as each stroke reverses.
        const V shoulder=root+f.v(side*16,6,3);
        const V elbow=root+f.v(side*(24+12*a),3+a*(8+13*beat),-7-3*a);
        const V wrist=root+f.v(side*(24+25*a),-2+a*(12+23*beat),-13+a*(14+6*lag));
        const V flat=f.v(side*(1-a),a,0);
        const V chord=f.v(0,1-a, -a);
        for(int j=0;j<6;++j) {
            const double u=j/5.;
            const double extend=1-.37*u;
            const double tipHeight=5+extend*(46*beat-10*lag);
            const V tip=root+f.v(side*((20+5*u)*(1-a)+a*(80-22*u-12*beat*beat)),
                         (-14+17*u)*(1-a)+tipHeight*a,
                         (-38+7*u)*(1-a)+(-7-34*u+7*lag)*a);
            const V start=wrist+(elbow-wrist)*(.65*u)+f.v(0,-3+9*u,0)*(1-a);
            plume(start,tip,chord,4.1+1.8*a,2.4,plumage->primaries[j/2]);
        }
        for(int j=0;j<4;++j) {
            const double u=j/3.;
            const V a0=shoulder+f.v(side*5,-6+10*u,-1);
            const V a1=wrist+f.v(side*(1+11*a-3*u),(-8+14*u)*(1-a)+a*(4*beat-5*lag),
                                -12+(3-20*u)*a)+flat*(2+2*u);
            plume(a0,a1,chord,6.3+1.9*a,3.6,plumage->primaries[2]);
        }
        plume(shoulder-f.v(side*6,1,0),elbow+(wrist-elbow)*.92,chord,13.1,7.8,plumage->coverts[0]);
        const V cover=elbow+flat*1.7;
        const V leading=shoulder+flat*6.2+f.v(0,3*(1-a),6*(1-a));
        const V back=cover+f.v(side*(-3+12*a),-8*(1-a)+9*a*beat,-15+8*a);
        plume(leading,back,chord,12.4,6.8,plumage->coverts[0]);
        for(int i=-1;i<=1;++i) {
            const V base=leading+chord*(i*3.3)+flat*2.9;
            const V tip=back+chord*(i*6.8)+flat*4.9+(leading-back)*(.21+.05*i);
            plume(base,tip,chord,5.45,3.2,plumage->coverts[1],Mat::Cover);
        }
        plume(leading+flat*1.7,cover+flat*5.8,chord,9.5,4.2,plumage->coverts[2],Mat::Cover);
    }

    void model() {
        const auto& p=pose;
        const Frame cam=Frame{}.pitch(std::asin(CatRig::SE));
        const Frame toward=cam.yaw(p.yaw);
        const Frame body=toward.roll(-p.tilt-p.spin-p.stepLean-p.tumble).pitch(p.bank+.014*p.breath);
        const V root=cam.v(p.sway,32+p.lift-4*p.nap+.5*p.breath+p.stepBob-6*p.crouch,0);
        const Frame tail=body.yaw(p.tailSwing).pitch(.12*p.tailFan);
        const double fan=kind==BirdKind::Budgie ? 8.0 : (kind==BirdKind::Cockatiel ? 6.5 : 5.3);
        // A short fan for lovebirds, and graduated narrow tail feathers for
        // the longer-tailed species. Keep the tips within the sprite buffer.
        for(int k=-2;k<=2;++k) {
            const double u=std::abs(k)*.5;
            const V a=root+body.v(k*3,-7,-13);
            const double length=plumage->tailLength*(1.-u*(kind==BirdKind::Lovebird?.14:.36));
            const V b=root+tail.v(k*(plumage->tailFan+3*p.flying+fan*p.tailFan),
                                 -24+u*6+6*p.flying+2*p.beat*p.flying,-length-3*p.flying);
            const double width=plumage->tailFan*.86;
            plume(a,b,body.x,width,2.9,plumage->tail[std::abs(k)]);
            plume(a+body.y*1.1,a+(b-a)*.64+body.y*1.7,body.x,width,2.4,plumage->tail[2]);
        }
        for(double side:{-1.,1.}) {
            const double tuck=std::max(p.flying,p.feetTuck);
            const int i=side<0?0:1;
            const Frame planted=toward.yaw(p.stepYaw[i]);
            const bool stepping=p.stepBob>0 || p.stepX[i]!=0 || p.stepZ[i]!=0;
            const double kick=std::max(0.,side*p.kick);
            const Frame toeFrame=stepping ? planted.pitch(-.019*p.stepLift[i]) : body.pitch(.48*p.pedal*side+.5*kick);
            const V tucked=root+body.pitch(-p.bank*p.peck).v(side*(10+4.8*p.dazed),
                    -29+12*tuck+4*p.nap-.5*p.breath+6*p.crouch+7*kick+4*p.pedal*side,
                    4-13*tuck+8*p.pedal*side+5*kick+6*p.dazed);
            const V foot=stepping
                ? mix(toward.v(side*10+p.stepX[i],3+p.stepLift[i],4+p.stepZ[i]),tucked,smooth(p.flying/.65))
                : tucked;
            const V knee=root+body.v(side*10,-18,1);
            plume(knee,foot,body.x,3.4,3.45,0xD87938,Mat::Claw);
            for(int k=-1;k<=1;++k) {
                const V tip=foot+toeFrame.v(5.3*k,-.5,10-std::abs(k)*2.6);
                plume(foot-toeFrame.z*4,tip,toeFrame.x,2.6,2.35,0xFF9C46,Mat::Claw);
            }
            plume(foot+toeFrame.z*2,foot-toeFrame.z*9,toeFrame.x,2.6,2.25,0xE28230,Mat::Claw);
        }
        const Frame belly=body.pitch(.2);
        egg(root,belly,{plumage->bodyWidth+1.7*p.nap+3*p.crouch+3.2*p.puff,
                       27.2-2*p.nap+.7*p.breath-4.8*p.crouch+1.25*p.puff,
                       (kind==BirdKind::Lovebird?28.:26.6)+2.1*p.puff},0x62D941,Mat::Breast);
        for(double side:{-1.,1.})wing(root,body,side);
        const V skull=root+body.v(0,24-6*p.nap-7*p.peck-2*p.holding+.85*p.breath+p.headBob-4.3*p.crouch,
                                    8+5*p.flying+8*p.peck+3*p.holding-6*p.nap+p.stepReach);
        const Frame eyes=body.yaw(p.headYaw+.76*p.glance-.42*p.nap)
                        .pitch(-.22-.15*p.flying+.38*p.peck+.27*p.nap+.16*p.holding+p.nod)
                        .roll(p.glance-.29*p.nap);
        // Extend the neck as the bird pecks so the shortened bill reaches
        // exactly the same point on the millet as before.
        const V reach=tipVector(eyes.pitch(-.095*p.beak))*(1-headScale);
        skullCenter=skull+body.v(0,-1.2,1.2)*(1-p.peck)+reach*p.peck;
        head(skullCenter,eyes,headScale);
    }

    static void star(Canvas2D& c,double x,double y,double r,unsigned color) {
        c.save(); c.translate(x,y); c.beginPath(); c.moveTo(0,-r);
        c.quadraticCurveTo(.16*r,-.18*r,r,0); c.quadraticCurveTo(.16*r,.18*r,0,r);
        c.quadraticCurveTo(-.16*r,.18*r,-r,0); c.quadraticCurveTo(-.16*r,-.18*r,0,-r);
        c.closePath(); c.setStrokeStyle(RGBA::fromHex(0xFFFDF6)); c.setLineWidth(3.1); c.stroke();
        c.setFillStyle(RGBA::fromHex(color)); c.fill(); c.restore();
    }
    static void wishStar(Canvas2D& c,double x,double y,double size,double tilt,unsigned color) {
        c.save(); c.translate(x,y); c.rotate(tilt);
        c.beginPath();
        for(int j=0;j<10;++j) {
            const double theta=PI*(j*.2-.5),r=(j%2?.47:1.)*size;
            const double xx=r*std::cos(theta),yy=r*std::sin(theta);
            if(j==0)c.moveTo(xx,yy);else c.lineTo(xx,yy);
        }
        c.closePath(); c.setStrokeStyle(RGBA::fromHex(0xFFFEF0));c.setLineWidth(3.0);
        c.stroke(); c.setFillStyle(RGBA::fromHex(color));c.fill();c.restore();
    }

    void halo(Canvas2D& c,const BirdPose& p) const {
        // The ring follows the actual head through the stumble and the fall.
        // Place the front stars last and make them larger on the near arc.
        const double x=skullCenter.x*.96,y=std::max(-128.,-skullCenter.y-39*headScale);
        const double radius=30+7*p.stars;
        const double tilt=.09*std::sin(1.4*p.orbit)-.12*p.tumble;
        c.save(); c.translate(x,y); c.rotate(tilt); c.setGlobalAlpha(p.stars);
        for(int j=0;j<4;++j) {
            const double a=p.orbit+TAU*j/4;
            c.beginPath();
            c.ellipse(0,0,radius,10,0,a+.35,a+1.05);
            c.setStrokeStyle(RGBA::fromHex(0xFFF7DB,216));c.setLineWidth(3.8);c.stroke();
            c.setStrokeStyle(RGBA::fromHex(0xF6AD2A,202));c.setLineWidth(1.35);c.stroke();
        }
        for(int layer=0;layer<2;++layer) for(int j=0;j<4;++j) {
            const double a=p.orbit+TAU*j/4,z=std::sin(a);
            if((z>=0)!=(layer==1))continue;
            const double r=(7.0+z*2.2)*(j%2?.86:1.);
            wishStar(c,radius*std::cos(a),10*z,r,.44*std::sin(2*a)+j,
                     j%2?0xFF9D20:0xFFCA26);
        }
        c.restore();
    }

    void emotion(Canvas2D& c,const BirdPose& p) const {
        if(p.stars>.01) halo(c,p);
        if(p.impact>0 && p.impact<1) {
            const double t=p.impact;
            c.save(); c.setGlobalAlpha(1-smooth(t));
            for(double d:{-1.,1.}) {
                const double x=p.sway+d*(23+31*t);
                for(int j=0;j<3;++j) {
                    const double r=(3.6+j*1.7)*(.8+.6*t);
                    c.beginPath(); c.arc(x+d*(j-1)*6,2-(4+j*6)*t,r,0,TAU);
                    c.setFillStyle(RGBA::fromHex(0xFFF9E8,226));c.fill();
                }
                star(c,x+d*6,-20-18*t,6,0xFFB429);
            }
            c.restore();
        }
        if(p.hearts>.015) {
            // Stagger small hearts from either cheek, rather than pinning
            // one symbol to a fixed corner while the bird turns.
            for(int j=0;j<3;++j) {
                const double t=std::fmod(p.heartPhase+j/3.,1.);
                const double pulse=std::sin(PI*t);
                const double s=(j==2?.70:1.)*(.42+.57*pulse);
                c.save();
                const double side=j==1?-1.:1.;
                const double lane=j==2 ? 11.+3*std::sin(TAU*t) : side*(32+15*t+3*std::sin(TAU*t));
                c.translate(skullCenter.x*.73+lane,
                            -skullCenter.y-(j==2?38+27*t:10+43*t));
                c.rotate(side*(.14+.15*std::sin(TAU*t)));
                c.scale(s,s);
                c.setGlobalAlpha(p.hearts*std::min(1.,pulse*2.6));
                c.beginPath();c.moveTo(0,10);
                c.bezierCurveTo(-22,-2,-6,-16,0,-6);
                c.bezierCurveTo(6,-16,22,-2,0,10);
                c.closePath();c.setLineWidth(4.1);c.stroke();
                c.setFillStyle(RGBA::fromHex(j==1?0xFF799B:0xFA4267));c.fill();
                c.beginPath();c.arc(-4.1,-4,1.8,0,TAU);
                c.setFillStyle(RGBA::fromHex(0xFFE9EB));c.fill();c.restore();
            }
        }
        if(p.gleam>.02) {
            star(c,-35,-38-10*p.gleam,6*p.gleam,0xFFBA31);
            star(c,38,-34+8*p.gleam,8*p.gleam,0xFFCA35);
        }
    }

    void effects(Canvas2D& c) const {
        const auto& p=pose;
        const double dir=std::sin(p.yaw)<0?-1:1;
        c.save(); c.setStrokeStyle(RGBA::fromHex(0xFFFDF6));
        if(p.spark>.02) {
            star(c,billTip.x+dir*8,-billTip.y+7,8*p.spark,0xFFAD0C);
            star(c,billTip.x+dir*16,-billTip.y-1,4*p.spark,0xFFC629);
        }
        if(p.nap>.55) for(int i=0;i<2;++i) {
            const double f=std::fmod(p.fxPhase+i*.5,1.);
            c.save(); c.translate(dir*(20+24*f),-68-33*f); c.rotate(-.2);
            c.scale(.64+f*.4,.64+f*.4);
            c.setGlobalAlpha(std::min(1.,(p.nap-.55)*2.9)*std::sin(PI*f));
            c.beginPath(); c.moveTo(-5,-5); c.lineTo(5,-5); c.lineTo(-5,5); c.lineTo(5,5);
            c.setLineWidth(6.8); c.stroke(); c.setLineWidth(3.15);
            c.setStrokeStyle(RGBA::fromHex(0x3C607E));c.stroke();c.restore();
        }
        emotion(c,p);
        c.restore();
    }

public:
    void draw(Canvas2D& c,const BirdPose& p,double x,double y,double scale,
              BirdKind species=BirdKind::Budgie) {
        kind=species;
        plumage=&plumageFor(kind);
        if (!begin(c,x,y,scale,false))return;
        pose=p;
        c.save(); c.translate(x,y); c.scale(scale,scale);
        beginShadow(c);
        model(); paintShadow(c); composite(c); effects(c); c.restore();
    }

    void icon(Canvas2D& c,BirdKind species=BirdKind::Budgie) {
        kind=species;
        plumage=&plumageFor(kind);
        pose={};
        shadeW=shadeH=0;
        const bool crest=kind==BirdKind::Cockatiel;
        if(!begin(c,c.width()*.48,c.height()*(crest?.615:.5),c.width()/(crest?80.:66.),true))return;
        head({0,0,0},Frame{}.yaw(.49).pitch(.10),1.);composite(c);
    }
};
} // namespace cat
