#pragma once
#include "authored_plume_mesh_model.hpp"

namespace moonflight {
// The three magnetic exhausts have no measured photographs. In units of
// exit diameter, ballistic spreading gives rho/rho0 = (r0/r)^2. At fixed
// ionization and temperature the optically thin free-free emission scales
// as rho^2. Integrating across a chord supplies one factor of r, leaving
// (r0/r)^3 on axis. Angles, color and exposure are illustrative.
inline AuthoredPlumeModel fusion_plume_model(const Json& look,bool simple){
    const double slope=std::tan(number(look,"halfAngleDeg")*PI/180.);
    const bool enhanced=flag(look,"enhanced");
    const bool pinch=text(look,"referenceProfileId")=="fusion-z-pinch";

    AuthoredPlumeModel out;
    auto& root=out.root;
    root.width=1.;
    root.length=7.5;
    const double radius_limit=.5+root.length*slope;
    // Z-pinch artwork uses stations 24..732. The exit plane is the origin.
    const double station=number(look,"lengthDiameters")/708.;
    root.bounds_min={pinch?-562.5*station:0.,-radius_limit};
    root.bounds_max={root.length,radius_limit};
    out.vertices.reserve(simple?10000:50000);
    using Tint=std::array<double,3>;
    using Vertex=AuthoredPlumeVertex;
    auto point=[&](double x,double y,Tint rgb,double a){
        // Zero displacement in the editor's throttle transport. Changing
        // yield dims the column without pulling it away from the coils.
        return Vertex{{x,y},{0,0},root.length,{1.,0.,x,y},
            {float(rgb[0]),float(rgb[1]),float(rgb[2]),float(std::clamp(a,0.,1.))}};
    };
    // Quads share the same coordinate samples on either side of each seam.
    // Tessellate once per model/LOD. Subsequent frames only send modulation.
    auto surface=[&](int nx,int ny,auto sample){
        std::vector<Vertex> row(ny+1);
        for(int j=0;j<=ny;++j)row[j]=sample(0.,double(j)*2/ny-1.);
        for(int i=1;i<=nx;++i){
            auto a=row[0],d=sample(double(i)/nx,-1.);
            row[0]=d;
            for(int j=1;j<=ny;++j){
                auto b=row[j],c=sample(double(i)/nx,double(j)*2/ny-1.);
                out.vertices.insert(out.vertices.end(),{a,d,c,a,c,b});
                row[j]=c;a=b;d=c;
            }
        }
    };
    // Integrate the optically thin emissivity along the observer's ray.
    // One normalized profile per nozzle, shared by the guide and the free
    // expansion. A smooth, finite-edge density is assumed, not measured.
    const int radial=simple?20:56;
    std::vector<double> sight(radial+1);
    for(int j=0;j<=radial;++j){
        const double b=double(j)*2/radial-1.;
        const double chord=std::sqrt(std::max(0.,1.-b*b));
        constexpr int samples=48;
        double sum=0.;
        for(int k=0;k<samples;++k){
            const double z=chord*(k+.5)/samples;
            const double r2=b*b+z*z;
            const double density=(1.-r2)*std::exp(-(pinch?1.65:.85)*r2);
            sum+=density*density;
        }
        sight[j]=chord*sum/samples;
    }
    const double on_axis=sight[radial/2];
    // Normalize to the exit: the steady mass flux, velocity and absolute
    // emissivity cancel. Exposure and palette are visual choices. Both
    // modes see the same gas. Enhanced maps weak columns with extra gain.
    const double gain=number(look,"exposure")*(enhanced?14.:1.);
    auto sample_column=[&](double x,double r,double b,double taper=1.){
        const int j=int(std::lround((b+1.)*.5*radial));
        const double column=(sight[j]/on_axis)/std::pow(2.*r,3.);
        const double q=gain*column;
        const double value=q/(1.+q);
        const Tint color=enhanced ? Tint{.40+.55*value,.66+.32*value,1.}
                                  : Tint{.73+.16*value,.81+.12*value,.95};
        return point(x,b*r,color,value*taper);
    };
    if(pinch){
        // Project the open bays of the two coil cages at the same stations
        // as fusion_visuals.cpp. The central coupler (560..599) and the
        // near faces of the coils are opaque. Leave their silhouettes intact.
        auto channel=[&](double start,double end,bool flare){
            surface(flare?10:2,radial,[&](double t,double b){
                const double y=start+(end-start)*t;
                const double r=flare?.185+.315*(y-599.)/133.:.185;
                return sample_column((y-732.)*station,r,b);
            });
        };
        double from=169.5;
        for(int k=0;k<15;++k){
            const double coil=181.+25.5*k;
            channel(from,coil-1.5,false);from=coil+1.5;
        }
        channel(from,560.,false);
        from=599.;
        for(int k=0;k<4;k++){
            const double coil=623.+35.5*k;
            channel(from,coil-1.2,true);from=coil+1.2;
        }
        channel(from,732.,true);
    }
    // More samples near the mouth. Feather only the distant mesh cutoff.
    surface(simple?28:64,radial,[&](double t,double b){
        const double x=root.length*t*t;
        const double fade=std::clamp((1.-t)*5.,0.,1.);
        return sample_column(x,.5+x*slope,b,fade*fade*(3.-2.*fade));
    });
    return out;
}

// Integrate the first harmonic over a simulation-frame exposure. Suppress
// unresolved pulses rather than showing false low-frequency beats. At these
// exhaust velocities the luminous near field clears in much less than a
// frame, so the pulse modulates the entire column, not a slow moving blob.
inline PlumeThrottleResponse fusion_plume_response(const Json& look,double level,double time){
    auto q=plume_throttle_response(level);
    const double hz=number(look,"pulseHz");
    const double cycles=hz*std::max(1./120.,number(look,"exposureSeconds",1./60.));
    const double resolved=std::clamp((.5-cycles)/.20,0.,1.);
    const double sinc=cycles>1e-8?std::sin(PI*cycles)/(PI*cycles):1.;
    const double factor=1.-.085*resolved*(1.-sinc*std::cos(2.*PI*std::remainder(time*hz,1.)));
    q.axial_scale=q.spread_scale=1.;
    q.level=q.opacity_scale=q.level*factor;
    return q;
}
}
