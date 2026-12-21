// Test only the native geometry backend. No game or rendering dependencies.
#include "ui/shadow_union_backend.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace moonflight::visual;
namespace {
using Mesh=std::vector<ShadowTriangle>;
using Cuts=std::vector<ShadowRing>;
using Failure=ShadowGeometryFailure;
using Clock=std::chrono::steady_clock;
ShadowRing circle(float x,float y,float radius,int n=24){
    ShadowRing p;
    for(int i=0;i<n;++i){
        double t=6.283185307179586*(i+.083)/n;
        p.push_back({float(x+radius*std::cos(t)),float(y+radius*std::sin(t))});
    }
    return p;
}
double cross(ShadowPoint a,ShadowPoint b,ShadowPoint c){
    return (double(b.x)-a.x)*(double(c.y)-a.y)-(double(c.x)-a.x)*(double(b.y)-a.y);
}
double area(const Mesh& tris){
    double total=0;
    for(const auto& t:tris){
        const auto a=std::abs(cross(t[0],t[1],t[2]))*.5;
        if(!std::isfinite(a)||a<=1e-14)throw std::runtime_error("invalid triangle");
        total+=a;
    }
    return total;
}
bool inside(ShadowPoint p,const Mesh& tris){
    for(const auto& t:tris){
        auto a=cross(t[0],t[1],p),b=cross(t[1],t[2],p),c=cross(t[2],t[0],p);
        if((a>=0&&b>=0&&c>=0)||(a<=0&&b<=0&&c<=0))return true;
    }
    return false;
}
void check(std::string name,const ShadowRing& face,const Cuts& cuts,size_t limit=65535){
    auto require=[&](bool ok,const char* reason){
        if(!ok)throw std::runtime_error(name+": "+reason);
    };
    ShadowRegion mask;Failure f;
    require(shadow_union(cuts,mask,f),"union");
    Mesh old,fast;
    auto begin=Clock::now();
    require(shadow_subtract_triangles(face,mask,limit,old,f)&&f==Failure::None,"reference failed");
    auto mid=Clock::now();
    require(armor_subtract_triangles(face,mask,limit,fast,f)&&f==Failure::None,"sweep failed");
    auto end=Clock::now();
    double a=area(old),b=area(fast);
    require(std::abs(a-b)<=std::max(1e-7,a*1e-5),"area");
    require(fast.size()*3<=limit,"mesh overflow");
    size_t samples=0;
    auto point=[&](ShadowPoint p){
        require(inside(p,old)==inside(p,fast),"coverage");
        ++samples;
    };
    for(int i=0;i<103;++i)for(int j=0;j<73;++j)
        point({float((i+.38183)*100/103),float((j+.72893)*100/73)});
    for(const auto& hole:cuts){
        ShadowPoint center{};
        for(auto p:hole){center.x+=p.x/hole.size();center.y+=p.y/hole.size();}
        point(center);
    }
    Mesh small=fast;
    if(!old.empty()){
        require(!armor_subtract_triangles(face,mask,2,small,f)&&f==Failure::VertexBudget&&small.empty(),"partial mesh on budget failure");
        // Force a tighter budget than scan conversion can use, and check
        // complete recovery through the general triangulator.
        if(fast.size()>old.size()){
            require(armor_subtract_triangles(face,mask,old.size()*3,small,f)&&f==Failure::None,"budget fallback");
            require(small.size()<=old.size()&&std::abs(area(small)-a)<=1e-7,"fallback area");
        }
    }else require(armor_subtract_triangles(face,mask,0,small,f)&&small.empty(),"fully removed face");
    auto us=[](auto delta){return std::chrono::duration<double,std::micro>(delta).count();};
    std::cout<<std::setprecision(12)<<"{\"name\":\""<<name<<"\",\"cuts\":"<<cuts.size()
        <<",\"vertexBudget\":"<<limit<<",\"samples\":"<<samples<<",\"oldArea\":"<<a<<",\"area\":"<<b
        <<",\"referenceVertices\":"<<old.size()*3<<",\"vertices\":"<<fast.size()*3
        <<",\"budgetChecked\":true,\"coverageDifferences\":0,\"referenceUs\":"<<us(mid-begin)<<",\"sweepUs\":"<<us(end-mid)<<"}"<<std::endl;
}
}
int main()try{
    const ShadowRing box={{0,0},{100,0},{100,100},{0,100}};
    check("blank",box,{});
    check("outside",box,{circle(125,82,5)});
    check("covered",box,{circle(50,50,86)});
    check("overlap",box,{circle(40,41,21),circle(56,53,20),circle(58,38,19),circle(56,54,3)});
    check("edge",box,{circle(0,12,10),circle(68,95,9),circle(95,10,10),circle(100,50,14)});
    check("concave",{{0,0},{0,100},{35,100},{35,48},{60,48},{68,87},{100,100},{100,0}},
          {circle(20,33,14),circle(26,82,18),circle(55,52,11),circle(84,23,9)});
    check("island",box,{circle(31,50,15),circle(50,31,15),circle(69,50,15),circle(50,69,15)});
    check("separate",box,{circle(50,4,16),circle(53,32,17),circle(48,60,14),circle(52,87,18)});
    Cuts dense;
    for(int i=0;i<128;++i)dense.push_back(circle(.5f+i*.777f,5.f+(37*i)%90,.32f,12));
    check("dense",box,dense);
    Cuts column;
    for(int i=0;i<72;++i)column.push_back(circle(45.f,1.f+i*1.38f,.4f,12));
    check("deep-column",box,column);
    Cuts saturated;
    for(int i=0;i<512;++i)saturated.push_back(circle(.19f+i*.194f,3.f+(37*i)%94,.081f,12));
    check("saturated",box,saturated);
    check("saturated-face",box,saturated,262143);
    return 0;
}catch(const std::exception& e){
    std::cerr<<e.what()<<std::endl;return 1;
}
