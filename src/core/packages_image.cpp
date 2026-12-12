#include "packages.hpp"
#include <array>
#include <stdexcept>

namespace moonflight {
namespace {
using Pixel=std::array<double,4>;
struct ColorFieldFitter {
    int width,height;
    double tolerance,max_error=0;
    size_t leaves=0;
    bool limited=false;
    std::vector<Pixel> pixels;
    Json nodes=Json::array();
    struct Region {int x,y,w,h;};
    const Pixel& pixel(int x,int y) const{return pixels[size_t(y)*width+x];}
    std::array<int,16> fit(Region r) const {
        std::array<Pixel,4> sums{};double xx=0,yy=0;
        for(int x=0;x<r.w;++x){double u=(x+.5)/r.w-.5;xx+=u*u;}
        for(int y=0;y<r.h;++y){double v=(y+.5)/r.h-.5;yy+=v*v;}
        for(int y=0;y<r.h;++y)for(int x=0;x<r.w;++x){double u=(x+.5)/r.w-.5,v=(y+.5)/r.h-.5;const auto& p=pixel(r.x+x,r.y+y);for(int c=0;c<4;++c){sums[0][c]+=p[c];sums[1][c]+=u*p[c];sums[2][c]+=v*p[c];sums[3][c]+=u*v*p[c];}}
        std::array<int,16> result{};
        for(int corner=0;corner<4;++corner){double u=corner==1||corner==2?.5:-.5,v=corner>=2?.5:-.5;for(int c=0;c<4;++c){double a=sums[0][c]/(r.w*r.h),b=xx>0?sums[1][c]/(xx*r.h):0,d=yy>0?sums[2][c]/(yy*r.w):0,e=xx*yy>0?sums[3][c]/(xx*yy):0;result[size_t(corner)*4+c]=std::clamp(int(std::lround(a+b*u+d*v+e*u*v)),-4096,4096);}}
        return result;
    }
    double error(Region r,const std::array<int,16>& coeff) const {
        double result=0;for(int y=0;y<r.h;++y)for(int x=0;x<r.w;++x){double u=(x+.5)/r.w,v=(y+.5)/r.h;const auto& p=pixel(r.x+x,r.y+y);for(int c=0;c<4;++c){double predicted=(1-u)*(1-v)*coeff[c]+u*(1-v)*coeff[4+c]+u*v*coeff[8+c]+(1-u)*v*coeff[12+c];result=std::max(result,std::abs(p[c]-predicted)/255);}}return std::min(1.,result);
    }
    size_t encode(Region r,int depth){
        size_t index=nodes.size();nodes.push_back(Json::object());auto coeff=fit(r);double deviation=error(r,coeff);
        // Four-way refinement gives at most 4096 leaves / 5461 nodes at depth 6.
        // Splits fall between source pixels, preserving hard color boundaries.
        if(deviation<=tolerance||depth==6||(r.w==1&&r.h==1)){
            nodes[index]={{"coeff",coeff}};++leaves;max_error=std::max(max_error,deviation);limited=limited||deviation>tolerance;return index;
        }
        int left=r.w/2,top=r.h/2;Json children=Json::array();
        if(r.w>1&&r.h>1){children.push_back(encode({r.x,r.y,left,top},depth+1));children.push_back(encode({r.x+left,r.y,r.w-left,top},depth+1));children.push_back(encode({r.x+left,r.y+top,r.w-left,r.h-top},depth+1));children.push_back(encode({r.x,r.y+top,left,r.h-top},depth+1));nodes[index]={{"axis","xy"},{"at",Json::array({double(r.x+left)/width,double(r.y+top)/height})},{"children",children}};}
        else if(r.w>1){children.push_back(encode({r.x,r.y,left,r.h},depth+1));children.push_back(encode({r.x+left,r.y,r.w-left,r.h},depth+1));nodes[index]={{"axis","x"},{"at",double(r.x+left)/width},{"children",children}};}
        else {children.push_back(encode({r.x,r.y,r.w,top},depth+1));children.push_back(encode({r.x,r.y+top,r.w,r.h-top},depth+1));nodes[index]={{"axis","y"},{"at",double(r.y+top)/height},{"children",children}};}
        return index;
    }
};
}
Json image_to_procedural_color(int width,int height,const std::vector<uint8_t>& rgba,double tolerance){
    if(width<1||height<1||width>512||height>512||rgba.size()!=size_t(width)*height*4)throw std::invalid_argument("图片转换需要 1–512 像素的 RGBA8 图像");
    if(!std::isfinite(tolerance)||tolerance<0||tolerance>1)throw std::invalid_argument("图片简化误差必须在 0–1 之间");
    ColorFieldFitter fitter{width,height,tolerance};fitter.pixels.resize(size_t(width)*height);
    for(size_t i=0;i<fitter.pixels.size();++i){double alpha=rgba[i*4+3]/255.;for(int c=0;c<3;++c)fitter.pixels[i][c]=rgba[i*4+c]*alpha;fitter.pixels[i][3]=rgba[i*4+3];}
    fitter.encode({0,0,width,height},0);
    return {{"width",width},{"height",height},{"format","procedural-color-field-v1"},{"colorSpace","srgb"},{"coefficientSpace","premultiplied-srgb8"},{"nodes",std::move(fitter.nodes)},{"leaves",fitter.leaves},{"tolerance",tolerance},{"maxError",fitter.max_error},{"limited",fitter.limited}};
}
}
