#include "chemical_engine_collision.hpp"
#include "chemical_engine_geometry.hpp"
#include "collision_detail.hpp"
#include <limits>
namespace moonflight {
namespace {
struct Piece {CollisionRing ring;bool protected_body=false;};
bool contains(const CollisionRing& ring,Vec2d p){bool positive=false,negative=false;for(size_t i=0;i<ring.size();++i){auto a=ring[i],e=ring[(i+1)%ring.size()]-a;double side=e.x*(p.y-a.y)-e.y*(p.x-a.x);positive|=side>1e-10;negative|=side< -1e-10;}return ring.size()>=3&&!(positive&&negative);}
bool covered(const std::vector<Piece>& pieces,Vec2d p){for(const auto& piece:pieces)if(contains(piece.ring,p))return true;return false;}
// Maximize each support plane over the actual cubic, including interior
// extrema. Dense optical samples alone cannot guarantee curve enclosure.
double support(const NtrSurface& s,Vec2d n,double lo,double hi){
 double best=-std::numeric_limits<double>::infinity();bool smooth=s.role=="bell"||s.role=="sphere";
 for(size_t i=1;i<s.profile.size();++i){auto a=s.profile[i-1],b=s.profile[i];double left=std::max(lo,b.x),right=std::min(hi,a.x);if(left>right||a.x-b.x<1e-14)continue;
  double dx=b.x-a.x,u0=std::clamp((right-a.x)/dx,0.,1.),u1=std::clamp((left-a.x)/dx,0.,1.);
  auto value=[&](double u){double x=a.x+dx*u;best=std::max(best,n.x*x+n.y*s.center_y+std::abs(n.y)*chemical_surface_radius(s,x));};value(u0);value(u1);
  if(!smooth)continue;double m0=chemical_surface_slope(s,a.x)*dx,m1=chemical_surface_slope(s,b.x)*dx;
  double A=2*a.y-2*b.y+m0+m1,B=-3*a.y+3*b.y-2*m0-m1,C=m0;
  double qa=3*std::abs(n.y)*A,qb=2*std::abs(n.y)*B,qc=n.x*dx+std::abs(n.y)*C;
  auto root=[&](double u){if(u>u0&&u<u1)value(u);};if(std::abs(qa)<1e-14){if(std::abs(qb)>1e-14)root(-qc/qb);}else{double d=qb*qb-4*qa*qc;if(d>=0){root((-qb-std::sqrt(d))/(2*qa));root((-qb+std::sqrt(d))/(2*qa));}}
 }return best;
}
CollisionRing proxy(const NtrSurface& s,double lo,double hi,size_t budget){
 CollisionRing points;for(int i=0;i<=16;++i){double x=lo+(hi-lo)*i/16,r=chemical_surface_radius(s,x);points.push_back({x,s.center_y-r});points.push_back({x,s.center_y+r});}
 auto seed=medium_collision_hull(collision_convex_hull(std::move(points)),budget);
 double bottom=-support(s,{0,-1},lo,hi),top=support(s,{0,1},lo,hi);CollisionRing ring={{lo,bottom},{hi,bottom},{hi,top},{lo,top}};
 for(size_t i=0;i<seed.size();++i){auto e=seed[(i+1)%seed.size()]-seed[i];double len=e.length();if(len<1e-14)continue;Vec2d n{e.y/len,-e.x/len};ring=clip_convex_halfplane(ring,n,support(s,n,lo,hi)+1e-11);}
 return medium_collision_hull(collision_convex_hull(std::move(ring)),budget);
}
CollisionRing joined(const CollisionRing& a,const CollisionRing& b){auto result=a;result.insert(result.end(),b.begin(),b.end());return medium_collision_hull(collision_convex_hull(std::move(result)),6);}
void compact(std::vector<Piece>& pieces,size_t budget){
 // Only upper-body solids/bypasses may be coarsened together. In particular,
 // neither RD-180 mounting disk nor either bell can bridge the real gaps.
 while(pieces.size()>budget){size_t best_a=pieces.size(),best_b=pieces.size();double cost=std::numeric_limits<double>::infinity();CollisionRing best;
  for(size_t i=0;i<pieces.size();++i)if(!pieces[i].protected_body)for(size_t j=i+1;j<pieces.size();++j)if(!pieces[j].protected_body){auto ring=joined(pieces[i].ring,pieces[j].ring);double inflation=std::abs(polygon_area(ring))-std::abs(polygon_area(pieces[i].ring))-std::abs(polygon_area(pieces[j].ring));if(inflation<cost){cost=inflation;best_a=i;best_b=j;best=std::move(ring);}}
  if(best_a==pieces.size())break;pieces[best_a].ring=std::move(best);pieces.erase(pieces.begin()+best_b);
 }
}
}
CollisionGeometry chemical_engine_collision_geometry(const Json& d,bool detailed){
 if(!is_chemical_engine_definition(d))return {};auto g=chemical_engine_geometry(d);std::vector<Piece> pieces;const double h=number(d,"height");
 for(const auto& s:g.surfaces){if(s.profile.size()<2||s.role=="optical-fitting"||s.role=="fitting"||s.role=="flange")continue;
  const double lo=s.profile.back().x,hi=s.profile.front().x;if(hi-lo<1e-12)continue;
  if(s.role=="bell"){int slices=detailed?4:2;for(int i=0;i<slices;++i)pieces.push_back({proxy(s,lo+(hi-lo)*i/slices,lo+(hi-lo)*(i+1)/slices,detailed?10:6),true});}
  else if(detailed&&s.role!="sphere"){for(size_t i=1;i<s.profile.size();++i)if(s.profile[i-1].x-s.profile[i].x>1e-12)pieces.push_back({proxy(s,s.profile[i].x,s.profile[i-1].x,8),s.role=="mount"});}
  else pieces.push_back({proxy(s,lo,hi,s.role=="sphere"?(detailed?16:8):6),s.role=="mount"});
 }
 // Broad return ducts materially enlarge F-1/RS-25/YF-100 silhouettes. Tiny
 // plumbing, clamps and structural cage rods intentionally stay optical.
 auto solid=pieces;for(const auto& p:g.pipes){if(p.structural||p.radius<h*.026)continue;for(size_t i=1;i<p.points.size();++i){auto a=p.points[i-1],b=p.points[i],axis=b-a;double len=axis.length();if(len<1e-10)continue;Vec2d normal{-axis.y/len,axis.x/len};CollisionRing ring={a-normal*p.radius,b-normal*p.radius,b+normal*p.radius,a+normal*p.radius};bool internal=true;for(auto q:ring)internal=internal&&covered(solid,q);if(!internal)pieces.push_back({collision_convex_hull(std::move(ring)),false});}}
 if(!detailed){const bool twin=text(d,"chemicalVariant")=="rd180";compact(pieces,twin?12:10);size_t count=0;for(const auto& p:pieces)count+=p.ring.size();for(auto& p:pieces)if(count>(twin?96:72)&&p.ring.size()>6){size_t previous=p.ring.size();p.ring=medium_collision_hull(p.ring,6);count-=previous-p.ring.size();}}
 CollisionGeometry result;for(auto& p:pieces)if(p.ring.size()>=3&&std::abs(polygon_area(p.ring))>1e-14)result.push_back(std::move(p.ring));return result;
}
}
