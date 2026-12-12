// Deliberate dry-run batches exercise the production samplers and budgets
// without calling CanvasItem drawing outside _draw or uploading a GPU mesh.
Json impact_effect_visuals_self_test(Catalog& fragment_catalog){
    int checks=0;auto require=[&](bool yes,const char* why){++checks;if(!yes)throw std::runtime_error(std::string("Impact effects: ")+why);};
    auto finite_color=[](Color c){return std::isfinite(c.r)&&std::isfinite(c.g)&&std::isfinite(c.b)&&std::isfinite(c.a);};
    State birth{0,1e9,0,0,.41,.3,10};Json site={{"kind","impact"},{"timeS",10.},{"x",0.},{"y",0.},{"radiusM",.03},{"incidentJ",1e6},{"residualJ",2e5},{"visualEjectaEnergyJ",10000.},{"effectiveEjectaMassKg",.01},{"temperatureK",900.},{"penetrated",true},{"normalLocal",{{"x",1.},{"y",0.}}},{"relativeVelocityLocalMS",{{"x",-2000.},{"y",5000.}}},{"exitPositionM",{{"x",-.1},{"y",.2}}},{"birthState",state_to_json(birth)}};
    const auto raw=site;const auto physical=impact_ejecta_particles(site,8237,32);require(physical.particles.size()==32&&physical.energy_j<=physical.energy_budget_j*(1+1e-12),"existing core ejecta count and energy ledger are used");
    Json materials=Json::array();
    for(const auto* family:{"aluminum","steel","copper","ceramic","composite","polymer"}){
        const auto style=impact_material_family(family);double previous=3000.;for(double age:{0.,.02,.15,1.8}){double temperature=impact_fleck_temperature(3000.,.0002,age,style);require(std::isfinite(temperature)&&temperature>=285&&temperature<=previous+1e-8,"presentation flecks cool monotonically without adding heat");previous=temperature;}
        for(const auto& particle:physical.particles)for(double age:{.001,.04,.2}){auto visual=impact_fleck_visual(particle,style,age,37,{230,-180},79);require(!visual.visible||(finite_color(visual.body)&&finite_color(visual.edge)&&std::isfinite(visual.angle)&&std::isfinite(visual.radius)&&std::isfinite(visual.trail.x)&&std::isfinite(visual.trail.y)),"finite thermal/color/shape samples");if(style.kind!=ImpactChipKind::metal)require(!visual.streak,"ceramics and laminates do not become showers of metallic streaks");}
        materials.push_back({{"family",style.family},{"coldRGB",Json::array({style.cold.r,style.cold.g,style.cold.b})},{"densityKgM3",style.density},{"presentationHeatCapacityJKgK",style.heat_capacity}});
    }
    auto hottest=thermal_emission(2400.,.8);auto flash=impact_flash_visual(site,physical.energy_budget_j,.001,37,hottest);require(flash.visible&&finite_color(flash.color)&&flash.along<=28&&flash.across<flash.along,"contact flash is short and flattened along the surface");require(std::abs(flash.tangent.length()-1)<1e-6,"surface-oriented flash axis is normalized");for(double age:{-.01,.04,.08,.2,2.})require(!impact_flash_visual(site,physical.energy_budget_j,age,37,hottest).visible,"no flash before a hit or after its brief physical presentation");
    const double nan=std::numeric_limits<double>::quiet_NaN();require(!impact_flash_visual(site,physical.energy_budget_j,nan,37,hottest).visible&&!impact_flash_visual(site,physical.energy_budget_j,.001,nan,hottest).visible,"nonfinite flash inputs are rejected");require(!impact_flash_visual(site,0,.001,37,hottest).visible,"no impact energy means no flash");
    struct Probe {MoonFlightCanvas* value=memnew(MoonFlightCanvas);~Probe(){memdelete(value);}} probe;auto* view=probe.value;view->set_size({640,480});
    auto project=[](State s){return Vector2(float(320+s.x*1000*37),float(240-(s.y-1e9)*1000*37));};
    auto reset=[&]{view->effect_particle_count=0;view->effect_counts=Json::object();};
    // This is the same event-only path used after a projectile or its struck
    // component is removed. It is independent of breakup and particle flags.
    {
        reset();EffectBatch batch(view,false);
        Json normal_hit={{"normal",{{"x",0.},{"y",1.}}},{"depositedEnergyJ",40000.},{"projectileFragmented",false},{"projectilePowdered",false}};
        require(draw_kinetic_contact_flash(batch,normal_hit,{300,220},.018,6.),"ordinary recorded non-breakup contact produces visible surface geometry");
        require(number(view->effect_counts,"recordedContactFlashes")==1&&batch.generated_vertices>0&&view->effect_particle_count==0,"one flash submits bounded geometry without adding physical or simulated particles");
        require(!draw_kinetic_contact_flash(batch,normal_hit,{-1000,220},.002,6.)&&!draw_kinetic_contact_flash(batch,normal_hit,{300,220},.2,6.),"offscreen and expired contacts cannot create visible flash");
        normal_hit["depositedEnergyJ"]=0.;require(!draw_kinetic_contact_flash(batch,normal_hit,{300,220},0.,6.),"zero deposited work produces no hit flash");
    }
    size_t maximum_vertices=0;Json budgets=Json::array();
    for(int budget:{256,512,768,1024}){reset();view->effect_counts["particleBudget"]=budget;EffectBatch batch(view,false);for(int i=0;i<200;++i)impact_cloud(batch,site,birth,10.001,37,8237,project,"impactParticles",impact_material_family("steel"));require(view->effect_particle_count<=budget&&view->effect_particle_count>0,"same fleck reserves once and respects every quality budget");require(number(view->effect_counts,"glowMeshes")<=glow_limit&&number(view->effect_counts,"effectSources")<=source_limit,"flash and source counters stay globally bounded");require(batch.peak_vertices<=60000&&batch.generated_vertices>0,"transient shapes remain bounded batch geometry");require(number(view->effect_counts,"invalidEffectGeometryDropped")==0,"valid inputs never generate nonfinite geometry");maximum_vertices=std::max(maximum_vertices,batch.peak_vertices);budgets.push_back({{"limit",budget},{"particles",view->effect_particle_count},{"glows",number(view->effect_counts,"glowMeshes")},{"sources",number(view->effect_counts,"effectSources")}});}
    reset();{EffectBatch batch(view,false);for(int i=0;i<200;++i)draw_impact_flash(batch,{320,240},flash);require(number(view->effect_counts,"glowMeshes")==glow_limit&&number(view->effect_counts,"glowBudgetDropped")>0,"dense brief flashes obey the original global glow cap");}
    reset();{EffectBatch batch(view,false);for(int i=0;i<200;++i)impact_cloud(batch,site,birth,11.7,37,8237,project,"impactParticles");require(number(view->effect_counts,"effectSources")==source_limit&&view->effect_particle_count==0&&number(view->effect_counts,"glowMeshes")==0,"expired grains still respect the source cap without a persistent glow");}
    reset();{EffectBatch batch(view,false);for(double age:{-.01,2.,5.})impact_cloud(batch,site,birth,10+age,37,8237,project,"impactParticles");impact_cloud(batch,site,birth,nan,37,8237,project,"impactParticles");impact_cloud(batch,site,birth,10.01,nan,8237,project,"impactParticles");require(batch.generated_vertices==0&&view->effect_particle_count==0&&number(view->effect_counts,"glowMeshes")==0,"future, expired and invalid hits leave no geometry or lingering circles");}
    require(site==raw,"presentation never modifies the retained impact record");const auto after=impact_ejecta_particles(site,8237,32);require(after.energy_j==physical.energy_j&&after.energy_budget_j==physical.energy_budget_j&&after.effective_mass_kg==physical.effective_mass_kg,"core energy and mass budgets remain exact");for(size_t i=0;i<physical.particles.size();++i){const auto& a=physical.particles[i];const auto& b=after.particles[i];require(a.mass_kg==b.mass_kg&&a.radius_m==b.radius_m&&a.temperature_k==b.temperature_k&&a.ejection_ms.x==b.ejection_ms.x&&a.ejection_ms.y==b.ejection_ms.y&&a.local_position_m.x==b.local_position_m.x&&a.local_position_m.y==b.local_position_m.y,"material styling never reallocates mass, changes a trajectory or invents a physical fragment");}
    auto fragment_base=fragment_catalog.default_part("tank-small","fragment-source");
    Simulation fragment_world(&fragment_catalog);Json fading={{"cppFragment",true},{"fragmentMassKg",.2},{"age",5.},{"typeId","tank-small"}};
    require(fragment_visual_opacity(&fragment_world,fading)==1,"ordinary fragment remains fully opaque before its final interval");
    fading["age"]=5.825;require(std::abs(fragment_visual_opacity(&fragment_world,fading)-.5)<1e-5,"ordinary fragment fades halfway through its final 350 ms");
    fading["age"]=6.;require(fragment_visual_opacity(&fragment_world,fading)==0,"expired ordinary fragment leaves no persistent visible shell");
    fading["cppFluidRemnant"]=true;fading["fuelKg"]=.2;require(fragment_visual_opacity(&fragment_world,fading)==1,"finite wet inventory remains visible past the ordinary fragment deadline");
    fading["fuelKg"]=0.;fading["age"]=1.175;fading["cppDebrisRetireAtAgeS"]=1.35;require(std::abs(fragment_visual_opacity(&fragment_world,fading)-.5)<1e-5,"early collision retirement uses its own deadline rather than ordinary TTL");
    Json breakup={{"type","kinetic-contact"},{"projectileId","dust-test"},{"time",10.},{"position",{{"x",0.},{"y",1e9}}},{"targetVelocityMS",{{"x",7670.},{"y",12.}}},{"normal",{{"x",1.},{"y",0.}}},{"incomingRelativeVelocityMS",{{"x",-1200.},{"y",30.}}},{"projectileMassKg",.12},{"diameterM",.03},{"depositedEnergyJ",50000.},{"projectileFragmented",true},{"projectilePowdered",true}};
    const auto original_breakup=breakup;auto powder=projectile_breakup_site(breakup);auto powder_birth=state_from_json(powder.at("birthState"));
    require(powder_birth.vx==7.67&&powder_birth.vy==.012&&powder_birth.t==10.,"powder retains its real contact-time common orbital translation");
    auto rotating_breakup=breakup;rotating_breakup["targetSurfaceVelocityMS"]={{"x",7670.-80.},{"y",12.+45.}};auto rotating_dust=state_from_json(projectile_breakup_site(rotating_breakup).at("birthState"));
    require(rotating_dust.vx==(7670.-80.)/1000.&&rotating_dust.vy==(12.+45.)/1000.,"off-center rotating hits retain surface omega-cross-lever velocity rather than COM translation only");
    require(number(powder,"visualEjectaEnergyJ")<=number(breakup,"depositedEnergyJ")&&number(powder,"effectiveEjectaMassKg")<=number(breakup,"projectileMassKg"),"display-only powder stays inside the actual deposited work and projectile mass");
    reset();{EffectBatch batch(view,false);projectile_breakup_cloud(batch,breakup,{320,240},37,{0,1e9},10.001);require(batch.generated_vertices>0&&view->effect_particle_count>0,"actual fragmented event renders through the existing bounded ejecta batch");}
    reset();{EffectBatch batch(view,false);for(double age:{-.01,.35,.5,2.})projectile_breakup_cloud(batch,breakup,{320,240},37,{0,1e9},10+age);require(batch.generated_vertices==0&&view->effect_particle_count==0,"powder creates no atmospheric smoke or persistent particles after 350 ms");}
    require(breakup==original_breakup,"optical powder does not mutate core event, momentum, packet count or energy fields");
    Json fragment={{"id","source-cache-probe"},{"fragmentSource",fragment_base},{"fragmentPolygon",Json::array({{{"x",-.2},{"y",-.1}},{{"x",.2},{"y",-.1}},{{"x",0.},{"y",.2}}})},{"fragmentOriginX",.11},{"fragmentOriginY",-.07},{"temperatureK",600.}};
    auto legacy_source=[&](const Json& piece,bool detailed){auto source=piece.at("fragmentSource");strip_fragment_emitters(source);source["cppFragmentClip"]=Json::array();for(const auto& q:piece.at("fragmentPolygon"))source["cppFragmentClip"].push_back({{"x",number(q,"x")+number(piece,"fragmentOriginX")},{"y",number(q,"y")+number(piece,"fragmentOriginY")}});source["cppFragmentSurfaceOnly"]=!detailed;source["cppFragmentVariationSeed"]=visual::fragment_variation_seed(piece);source["temperatureK"]=number(piece,"temperatureK",285);source["health"]=std::max(.1,number(fragment_catalog.definition(source),"hp")*.7);return Json::array({source});};
    for(int sample=0;sample<6;++sample){if(sample==2)fragment["temperatureK"]=1200.;if(sample==3)fragment["fragmentPolygon"][0]["x"]=-.3;if(sample==4)fragment["fragmentSource"]["tankMaterial"]="carbon-fiber";if(sample==5)fragment["fragmentOriginY"]=.04;const auto original=fragment;const bool detailed=sample%2==0;auto lease=fragment_drawing_parts(fragment_catalog,fragment,detailed);require(lease.parts()==legacy_source(fragment,detailed),"cached fragment source exactly matches full preparation after heat, detail, geometry, material and origin changes");require(fragment==original,"fragment drawing cache never mutates physical debris");}
    clear_fragment_source_cache();
    for(int source=0;source<100;++source)for(int shard=0;shard<10;++shard){
        auto piece=fragment;piece["id"]="template-shard-"+std::to_string(source)+"-"+std::to_string(shard);
        piece["fragmentSource"]["id"]="template-parent-"+std::to_string(source);piece["fragmentOriginX"]=shard*.013;
        piece["temperatureK"]=300.+shard*50;const auto original=piece;const bool detailed=shard<2;
        auto lease=fragment_drawing_parts(fragment_catalog,piece,detailed);
        require(lease.parts()==legacy_source(piece,detailed),"1000 sibling shards preserve exact full parent material, clip, seed and live temperature preparation");
        lease.parts()[0]["cppFragmentOpacity"]=.2;
        require(piece==original,"parent template preparation does not change physical fragments");
    }
    require(fragment_sources.size()==100&&fragment_source_builds==100&&fragment_source_hits==900,"sibling shards share 100 complete prepared parents instead of 1000 full copies");
    require(fragment_source_bytes<=fragment_source_budget,"shared parent templates retain their explicit memory budget");
    Json source_template_proof={{"passed",true},{"exactSiblingPreparations",1000},{"parentTemplates",fragment_sources.size()},{"builds",fragment_source_builds},{"hits",fragment_source_hits},{"reservedEstimateBytes",fragment_source_bytes},{"budgetBytes",fragment_source_budget}};
    {
        auto outer=fragment_drawing_parts(fragment_catalog,fragment,true);const auto snapshot=outer.parts();
        auto sibling=fragment;sibling["id"]="nested-sibling";sibling["fragmentOriginY"]=-.41;sibling["temperatureK"]=1300.;
        {auto inner=fragment_drawing_parts(fragment_catalog,sibling,false);require(inner.parts()==legacy_source(sibling,false),"nested sibling has its own live clip and temperature");require(outer.parts()==snapshot,"nested draw cannot overwrite the outer fragment's prepared material");}
        clear_fragment_source_cache();require(outer.parts()==snapshot,"a drawing lease survives scene cache eviction without dangling JSON references");
    }
    clear_fragment_source_cache();
    require(fragment_sources.empty()&&fragment_source_bytes==0&&fragment_source_catalog==nullptr&&oversized_fragment_source.is_null(),"scene cache reset releases fragment sources and catalog identity");
    source_template_proof["nestedDrawIsolated"]=true;source_template_proof["leaseSurvivesCacheClear"]=true;
    const int bank_check_start=checks;
    for(int parent=0;parent<8;++parent){
        auto source=fragment_base;source["id"]="native-bank-parent-"+std::to_string(parent);source["tankMaterial"]=parent%2?"carbon-fiber":"metal";
        source["cppImpactSites"]=Json::array({{{"x",parent*.01},{"y",.02},{"radiusM",.03},{"penetrated",true},{"timeS",2.}}});
        const uint64_t handle=fragment_world.retain_debris_visual_source(source);
        for(int child=0;child<3;++child){
            auto piece=fragment;piece["id"]="native-bank-child-"+std::to_string(parent)+"-"+std::to_string(child);piece["fragmentSource"]=handle;piece["fragmentOriginX"]=child*.012;piece["temperatureK"]=285.+child*300.;
            const auto before=piece;const auto resolved=resolve_fragment_source(&fragment_world,piece);
            require(resolved.source&&*resolved.source==source&&resolved.owner==&fragment_world&&resolved.epoch==fragment_world.debris_visual_epoch()&&resolved.handle==handle,"bank source resolves to the real immutable parent and unique world stamp");
            auto expanded=piece;expanded["fragmentSource"]=source;
            auto lease=fragment_drawing_parts(fragment_catalog,piece,resolved,child==0);
            require(lease.parts()==legacy_source(expanded,child==0),"eight bank parents preserve complete legacy material/UV inputs, scars, live heat and per-shard clipping");
            require(piece==before,"bank drawing does not mutate the source handle or physical shard");
            fragment_world.debris.push_back(piece);
        }
    }
    require(fragment_source_builds==8&&fragment_source_bank_hits==16&&fragment_source_deep_checks==0,"only repeated matching owner/epoch/handle skips full source comparison");
    Json bank_proof={{"passed",true},{"parentSources",8},{"exactSiblingPreparations",24},{"immutableBankHits",fragment_source_bank_hits},{"deepChecksDuringSiblingDraws",fragment_source_deep_checks}};
    auto cow_piece=fragment_world.debris[0],bank_sibling=fragment_world.debris[1];const auto bank_original=*fragment_world.debris_visual_source(bank_sibling);
    fragment_world.edit_debris_visual_source(cow_piece)["tankMaterial"]="carbon-fiber";
    require(cow_piece["fragmentSource"].is_object()&&*fragment_world.debris_visual_source(bank_sibling)==bank_original,"copy-on-write changes only one child's inline artwork");
    auto cow_resolved=resolve_fragment_source(&fragment_world,cow_piece);require(cow_resolved.source&&!cow_resolved.owner&&!cow_resolved.handle,"COW inline sources cannot retain an immutable bank stamp");
    const auto deep_before=fragment_source_deep_checks;
    {auto lease=fragment_drawing_parts(fragment_catalog,cow_piece,cow_resolved,false);require(lease.parts()==legacy_source(cow_piece,false),"COW material changes take the full comparison/preparation path");}
    require(fragment_source_deep_checks==deep_before+1,"inline COW validates the complete source despite the same parent ID");
    {auto resolved=resolve_fragment_source(&fragment_world,bank_sibling);auto expanded=bank_sibling;expanded["fragmentSource"]=*resolved.source;auto lease=fragment_drawing_parts(fragment_catalog,bank_sibling,resolved,true);require(lease.parts()==legacy_source(expanded,true),"returning to an unchanged bank sibling restores its original material");}
    for(auto invalid:std::vector<Json>{Json(),Json(-1),Json(1),Json(1.0),Json("1"),Json(uint64_t(999999))}){auto bad=fragment;bad["fragmentSource"]=invalid;require(!resolve_fragment_source(&fragment_world,bad).source,"invalid or missing bank handles select the existing no-source fallback without inventing artwork");}
    require(!resolve_fragment_source(nullptr,bank_sibling).source,"an unsigned handle without its owning simulation is never resolved as artwork");
    auto legacy_inline=fragment;const auto legacy_resolved=resolve_fragment_source(&fragment_world,legacy_inline);
    require(legacy_resolved.source&&*legacy_resolved.source==legacy_inline["fragmentSource"]&&!legacy_resolved.owner,"legacy inline objects remain fully supported with no immutable fast stamp");
    const auto collected_handle=bank_sibling["fragmentSource"].get<uint64_t>();fragment_world.debris.clear();fragment_world.collect_debris_visual_sources();
    require(!resolve_fragment_source(&fragment_world,bank_sibling).source,"GC of an unreferenced parent cannot return an old cache's appearance");
    require(fragment_world.retain_debris_visual_source(bank_original)>collected_handle,"handles are not reused inside a world epoch after collection");
    Simulation reset_world(&fragment_catalog);auto reset_source=fragment_base;reset_source["id"]="native-bank-reset-source";auto reset_piece=fragment;reset_piece["fragmentSource"]=reset_world.retain_debris_visual_source(reset_source);
    const auto old_epoch=reset_world.debris_visual_epoch();const auto old_handle=reset_piece["fragmentSource"];
    {auto resolved=resolve_fragment_source(&reset_world,reset_piece);auto lease=fragment_drawing_parts(fragment_catalog,reset_piece,resolved,true);}
    auto root_part=fragment_catalog.default_part("tank-small","p-native-bank-reset-root");reset_world.reset({{"name","Native source-bank reset"},{"parts",Json::array({root_part})},{"rootId",text(root_part,"id")}},false);
    reset_source["tankMaterial"]="carbon-fiber";reset_piece["fragmentSource"]=reset_world.retain_debris_visual_source(reset_source);
    require(reset_piece["fragmentSource"]==old_handle&&reset_world.debris_visual_epoch()!=old_epoch,"same Simulation reset may reuse a handle only under a different world epoch");
    const auto reset_bank_hits=fragment_source_bank_hits,reset_deep=fragment_source_deep_checks;
    {auto resolved=resolve_fragment_source(&reset_world,reset_piece);auto expanded=reset_piece;expanded["fragmentSource"]=reset_source;auto lease=fragment_drawing_parts(fragment_catalog,reset_piece,resolved,true);require(lease.parts()==legacy_source(expanded,true),"reused handle after reset cannot display the previous world's material");}
    require(fragment_source_bank_hits==reset_bank_hits&&fragment_source_deep_checks==reset_deep+1,"reset stamp mismatch forces complete comparison before rebind");
    Simulation another_world(&fragment_catalog);auto another_piece=reset_piece;another_piece["fragmentSource"]=another_world.retain_debris_visual_source(reset_source);const auto rebindings=fragment_source_bank_rebindings;
    {auto resolved=resolve_fragment_source(&another_world,another_piece);auto lease=fragment_drawing_parts(fragment_catalog,another_piece,resolved,true);require(lease.parts()[0]["tankMaterial"]=="carbon-fiber","equal source in a different owner remains visually identical");}
    require(fragment_source_bank_rebindings==rebindings+1,"a different Simulation owner with equal contents deep-checks and rebinds instead of trusting its handle");
    bank_proof["assertions"]=checks-bank_check_start;bank_proof["copyOnWriteIsolated"]=true;bank_proof["badReferencesFallback"]=true;bank_proof["resetHandleReuseInvalidates"]=true;bank_proof["ownerChangeRevalidates"]=true;
    const int variation_start=checks;Json cosmetic=fragment;cosmetic["fragmentRadiusM"]=.35;cosmetic["age"]=.12;cosmetic["bornTimeS"]=10.;
    const auto original_cosmetic=cosmetic;const auto original_rng=fragment_world.rng_state;
    reset();{EffectBatch batch(view,false);draw_fragment_fracture_burst(batch,fragment_catalog,cosmetic,cosmetic.at("fragmentSource"),{320,240},.4,37.,1.f);require(batch.generated_vertices>0&&view->effect_particle_count>=2&&view->effect_particle_count<=6,"a real fragment's cosmetic burst submits bounded nonuniform chip geometry");}
    reset();{EffectBatch batch(view,false);for(int i=0;i<200;++i){auto sibling=cosmetic;sibling["id"]="variation-budget-"+std::to_string(i);draw_fragment_fracture_burst(batch,fragment_catalog,sibling,sibling.at("fragmentSource"),{320,240},.4,37.,1.f);}require(view->effect_particle_count<=particle_limit(view)&&number(view->effect_counts,"effectSources")<=source_limit&&batch.peak_vertices<=60000,"dense fracture bursts share all original particle, source and batch limits");}
    reset();{EffectBatch batch(view,false);for(double age:{-.01,.75,2.}){auto expired=cosmetic;expired["age"]=age;const auto before=expired;draw_fragment_fracture_burst(batch,fragment_catalog,expired,expired.at("fragmentSource"),{320,240},.4,37.,1.f);require(expired==before,"expired visual sampling preserves its physical source");}require(batch.generated_vertices==0&&view->effect_particle_count==0,"fracture bursts have no future or persistent expired geometry");}
    require(cosmetic==original_cosmetic&&fragment_world.rng_state==original_rng,"cosmetic sampling preserves the physical fragment and simulation RNG");
    for(uint32_t seed=0;seed<530;++seed)fracture_burst_for(seed,.35,visual::FractureStyle::metal);
    require(fracture_bursts.size()<=512,"cosmetic plans have an explicit bounded cache");
    Json variation_proof={{"passed",true},{"assertions",checks-variation_start},{"planCacheLimit",512},{"chipsPerFragmentLimit",6},{"mainFacesClippedToRealCarrier",true},{"physicalClipUnchanged",true},{"simulationRngUnchanged",true}};
    fracture_bursts.clear();fracture_burst_serial=fracture_burst_builds=0;
    clear_fragment_source_cache();
    require(ejecta_cache.size()<=256,"the existing ejecta cache remains bounded");
    return {{"passed",true},{"assertions",checks},{"sourceTemplateProof",source_template_proof},{"immutableSourceBankProof",bank_proof},{"fractureVariationProof",variation_proof},{"materials",materials},{"qualityBudgets",budgets},{"maximumBufferedVertices",maximum_vertices},{"particleLimitRange",Json::array({256,1024})},{"glowLimit",glow_limit},{"sourceLimit",source_limit},{"unchangedCoreEjectaParticles",physical.particles.size()},{"scope","production presentation sampling and dry-run geometry: material-sensitive radiation cooling, finite angular chips, brief surface flashes, global budgets and expired-hit silence; no GPU or collision-law claim"}};
}
