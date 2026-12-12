#pragma once
#include "orbit.hpp"
namespace moonflight {
// Entries retain the original ship-vector index. Radius is collisionRadius in
// metres; the index itself applies the existing projectile CCD's 3R envelope.
struct ProjectileBroadphaseBody {State state;double radius_m=0;bool active=true;};
struct ProjectileBroadphaseStats {size_t queries=0,refits=0,fallbacks=0,node_tests=0,body_candidates=0;};
class ProjectileBroadphase {
public:
    ProjectileBroadphase(const std::vector<ProjectileBroadphaseBody>&,double min_time,double max_time);
    // false requires the caller's complete original ship loop, never an empty
    // result. No query extends the frozen interval or truncates candidates.
    bool query(const State& from,const State& to,double radius_m,std::vector<size_t>& original_indices) const;
    // Call immediately after a body's velocity/pose/radius changes, before any
    // continuation query. Invalid replacement data makes queries fall back.
    void refit(size_t original_index,const ProjectileBroadphaseBody&);
    size_t size()const{return leaves_.size();}
    double min_time()const{return min_time_;}double max_time()const{return max_time_;}
    ProjectileBroadphaseStats stats()const{return stats_;}
private:
    struct Box {double x0=0,y0=0,x1=0,y1=0;bool empty=true;};
    struct Node {Box box;int parent=-1,left=-1,right=-1;size_t body=0;double max_radius_m=0;bool invalid=false;};
    std::vector<Node> nodes_;std::vector<int> leaves_;int root_=-1;
    double min_time_=0,max_time_=0;bool valid_domain_=false;size_t invalid_bodies_=0;
    // A phase-local instance belongs to one simulation thread. Scratch storage
    // and diagnostics are reused between queries without allocating per round.
    mutable std::vector<int> stack_;mutable ProjectileBroadphaseStats stats_;
    Node body_node(size_t,const ProjectileBroadphaseBody&)const;
    int build(std::vector<size_t>&,size_t,size_t,int,const std::vector<Node>&);
    void merge(int);
};
}
