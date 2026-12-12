#pragma once
#include <vector>
#include <unordered_map>
#include <cmath>
#include <cstdint>
#include <algorithm>
struct AssemblyDrawBox {float x0,y0,x1,y1;uint64_t mesh;};
inline bool assembly_draw_bounds_intersect(const AssemblyDrawBox&a,const AssemblyDrawBox&b){return a.x0<=b.x1&&a.x1>=b.x0&&a.y0<=b.y1&&a.y1>=b.y0;}
// A later mesh may move to its existing batch only when every intervening
// command it would cross has a disjoint conservative screen footprint.
// Overlapping instances keep their original relative order inside a batch.
inline std::vector<std::vector<size_t>> group_assembly_draws(const std::vector<AssemblyDrawBox>& commands){
 std::vector<std::vector<size_t>> groups;std::unordered_map<uint64_t,size_t> latest;std::unordered_map<uint64_t,std::vector<size_t>> cells;std::vector<size_t> visited(commands.size(),SIZE_MAX);size_t work=0;bool bounded=true;
 for(size_t i=0;i<commands.size();++i){const auto& box=commands[i];auto prior=latest.find(box.mesh);const bool consecutive=i>0&&commands[i-1].mesh==box.mesh;bool append=(bounded||consecutive)&&prior!=latest.end();size_t begin=append?groups[prior->second].front():i;int x0=int(std::floor(box.x0/16)),x1=int(std::floor(box.x1/16)),y0=int(std::floor(box.y0/16)),y1=int(std::floor(box.y1/16));if(int64_t(x1-x0+1)*int64_t(y1-y0+1)>4096){bounded=false;if(!consecutive)append=false;}
 if(append&&!consecutive)for(int x=x0;x<=x1&&append;++x)for(int y=y0;y<=y1&&append;++y){auto found=cells.find((uint64_t(uint32_t(x))<<32)|uint32_t(y));if(found==cells.end())continue;for(size_t previous:found->second){if(++work>1000000){bounded=append=false;break;}if(previous<=begin||visited[previous]==i||commands[previous].mesh==box.mesh)continue;visited[previous]=i;if(assembly_draw_bounds_intersect(box,commands[previous])){append=false;break;}}}
 if(append)groups[prior->second].push_back(i);else{latest[box.mesh]=groups.size();groups.push_back({i});}
 if(bounded)for(int x=x0;x<=x1;++x)for(int y=y0;y<=y1;++y)cells[(uint64_t(uint32_t(x))<<32)|uint32_t(y)].push_back(i);
 }
 return groups;
}
