// Direct geometry regression, independent of projectile energy. Only the
// report copies get display offsets. The simulation, ejecta and pre/post
// evidence retain the true origin and velocity of every piece at t=0.
void preview_fusion_break(MoonFlightApp& app,const std::string& name){
    const bool pinch=name=="lab-fusion-pinch",titan=name=="lab-fusion-titan";
    const std::string type=pinch?"engine-z-pinch":titan?"engine-daedalus-titan":"engine-daedalus-bronto";
    Simulation world(app.catalog.get());
    world.ships.emplace_back();
    auto& root=world.ships.front();
    root.id=world.player_id="lab-target";
    auto engine=app.catalog->default_part(type,"p-engine");
    const Json stock=app.catalog->definition(engine);
    engine["attached"]=true;engine["destroyed"]=false;
    engine["health"]=number(stock,"hp",100.);
    root.parts.push_back(engine);
    root.connections=app.catalog->connections(root.parts);
    root.stats=app.catalog->mass_properties(root.parts);
    const Json design={{"name","引擎定点切割 · 分解展示"},{"rootId","p-engine"},{"parts",root.parts}};
    root.blueprint=design;
    root.state.x=number(root.stats.at("com"),"x")*.001;
    root.state.y=1.e9+number(root.stats.at("com"),"y")*.001;
    auto origin=[](const Ship& ship,const Json& part){
        const auto& center=ship.stats.at("com");
        const Vec2d local{number(part,"x")-number(center,"x"),number(part,"y")-number(center,"y")};
        return Vec2d{ship.state.x*1000.,(ship.state.y-1.e9)*1000.}+rotate(local,ship.state.theta);
    };
    auto xy=[](Vec2d q){return Json::array({q.x,q.y});};
    const Vec2d before=origin(root,engine);
    Json proof={{"case",name},{"typeId",type},{"timeS",world.time},{"directGeometryCuts",true},
        {"explodedView",true},{"displayOffsetsOnly",true},{"preOriginM",xy(before)},
        {"preState",state_to_json(root.state)},{"massBeforeKg",number(root.stats,"massKg")},
        {"preThrustN",number(stock,"thrustN")},{"cuts",Json::array()},{"parts",Json::array()}};
    auto cut=[&](double x,double y,double r){
        const bool changed=cut_fusion_structure(root.parts.at(0),stock,{x,y},r);
        proof["cuts"].push_back({{"xM",x},{"yM",y},{"radiusM",r},{"removedMaterial",changed}});
    };
    if(pinch){
        for(double x:{0.,10.8})for(double y:{23.,15.,0.,-15.,-23.})cut(x,y*19.25/91.,.8);
    }else if(titan){
        for(double y:{-19.17,-10.6,-7.2,7.2,10.6,19.17})cut(65.,y,1.);
    }else{
        for(double y:{-10.,-6.,-2.,2.,6.,10.})cut(19.1,y,2.25);
    }
    world.split_disconnected();
    // Do not access root here: adding detached vessels can move its storage.
    Json bodies=Json::array(),parts=Json::array();
    auto debris=world.expanded_debris_records();
    double error=0.,retained=0.,debris_mass=0.;
    int inert=0;
    for(const auto& chip:debris)debris_mass+=number(chip,"fragmentMassKg",number(chip,"massKg"));
    for(const auto& ship:world.ships){
        const double center=number(ship.stats.at("com"),"x");
        const double side=pinch?(center<0.?-1.:center>10.8?1.:0.):center<(titan?65.:19.1)?-1.:1.;
        const Vec2d offset=pinch?Vec2d{9.*side,side==0.?7.:side*3.}:
            titan?Vec2d{17.*side,7.*side}:Vec2d{5.*side,3.*side};
        State display=ship.state;
        display.x+=offset.x*.001;display.y+=offset.y*.001;
        retained+=number(ship.stats,"massKg");
        bodies.push_back({{"id",ship.id},{"state",state_to_json(display)},{"parts",ship.parts},
                          {"mass",ship.stats},{"crashed",ship.crashed}});
        for(const auto& piece:ship.parts){
            parts.push_back(piece);
            const auto position=origin(ship,piece);
            error=std::max(error,(position-before).length());
            const bool dead=flag(piece,"cppFusionInert");
            if(dead)++inert;
            const auto& def=app.catalog->definition(piece);
            proof["parts"].push_back({{"id",text(piece,"id")},{"shipId",ship.id},
                {"postOriginM",xy(position)},{"postState",state_to_json(ship.state)},
                {"displayOffsetM",xy(offset)},{"displayOriginM",xy(position+offset)},
                {"cells",fusion_remaining(piece,def).size()},{"massKg",number(ship.stats,"massKg")},
                {"inert",dead},{"detached",flag(piece,"cppFusionDetached")},
                {"sectionFactor",propulsion_section_factor(piece)},{"thrustN",number(def,"thrustN")}});
        }
    }
    proof["sections"]=parts.size();proof["bodies"]=bodies.size();proof["inertSections"]=inert;
    proof["debris"]=debris.size();proof["debrisMassKg"]=debris_mass;
    proof["retainedMassKg"]=retained;proof["maxOriginErrorM"]=error;
    proof["massErrorKg"]=retained+debris_mass-number(proof,"massBeforeKg");
    Json report={{"status","定点切割分解图 · 仅为观察断面平移各段，未施加分离冲量"},
        {"time",world.time},{"live",true},{"parts",parts},{"state",bodies.at(0).at("state")},
        {"bodies",bodies},{"events",Json::array()},{"projectiles",Json::array()},{"debris",std::move(debris)}};
    app.cancel_laboratory();
    app.page="lab";app.lab_running=false;app.lab_elapsed=world.time;
    app.lab_parameters={{"mode","impact"},{"kind","sphere"},{"face","top"},{"targetPartId","p-engine"},
        {"blueprint",design},{"sourceBlueprint",design},{"lastReport",std::move(report)}};
    app.set_meta("lab_source",String("imported"));app.set_meta("lab_weapon_family",String("impact"));
    app.set_meta("lab_cutaway",false);app.set_meta("lab_particles",true);app.set_meta("lab_boxes",false);
    app.set_meta("lab_auto_frame",false);app.set_meta("lab_view_scale",pinch?7.3:titan?2.22:6.9);
    app.set_meta("lab_view_pan",Vector2());
    app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));
    app.rebuild();
}
