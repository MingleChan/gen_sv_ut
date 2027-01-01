// Component roles share the sampling clock and reset. The prefix and suffix
// describe logical checker names. Physical names may still use --map.
bool composable(const Profile& p){
    return p.id!="async_fifo" && !combined(p.id) && p.engine!="exhaustive" && p.id!="i2c_target" &&
           p.id!="sram" && p.id!="ahb_lite" && p.id!="saturate";
}

string qualify(const Interface& part,const string& role){
    if(role=="clk"||role=="rst_n")return role;
    return part.prefix+role+part.suffix;
}

void optionalRoles(Profile& p,const J& ports,const Options& opt,const string& prefix="",
                   const string& suffix="",bool allowAliases=true){
    // Sidebands which are legal at zero are initialized by the driver.
    vector<string> optional;
    if(p.id=="apb4") optional={"pprot"};
    if(p.id=="apb_rv")optional={"pprot","pstrb"};
    if(p.id=="ready_valid"||combined(p.id))optional.push_back("flush");
    if(p.id=="axi_lite"||p.id=="axi4"||p.id=="axi_lite_rv")optional.insert(optional.end(),{"awprot","arprot"});
    if(p.id=="axi4") for(string base:{"aw","ar"})
        for(string suffix:{"cache","lock","qos","region"}) optional.push_back(base+suffix);
    for(auto& role:optional) {
        const auto key=prefix+role+suffix;
        if(opt.mapping.contains(key)||std::any_of(ports.begin(),ports.end(),[&](const J& pin){
            return pin.at("direction")=="input" &&
                (key==role&&allowAliases?score(role,pin.at("name").get<string>())>0:
                 lower(pin.at("name").get<string>())==lower(key));
        })) p.roles[role]="input";
    }
}

// Only identifier tokens in built-in templates can be substituted. User
// values never become HDL fragments.
string scoped(const Interface& part,const string& source){
    static const std::set<string> local={"exercise","program_csr","pending","LANES","SLOTS",
        "length_of","location","wr","age","state","IDLE","WAIT_ACK","OK","EXPIRED",
        "full","send_word","bus_access","fill_fifo","drain_fifo"};
    string result;
    for(size_t start=0;start<source.size();){
        size_t end=start;
        while(end<source.size()&&sv::id_char(source[end]))++end;
        if(end==start){result+=source[start++];continue;}
        auto name=source.substr(start,end-start);
        if(part.profile.roles.contains(name))result+=qualify(part,name);
        else if(local.contains(name))result+=part.tag+name;
        else result+=name;
        start=end;
    }
    return result;
}

J describeInterfaces(const vector<Interface>& parts){
    J rows=J::array();
    for(auto& part:parts)
        rows.push_back({{"type",part.profile.id},{"prefix",part.prefix},{"suffix",part.suffix}});
    return rows;
}

// Infer repeated groups only from complete, disjoint port families. An
// incomplete interface must remain visible in the ordinary binding editor.
J inferInterfaces(const vector<Profile>& catalog,const J& ports){
    Dict pins;
    for(auto& pin:ports)pins[lower(pin.at("name").get<string>())]=pin.at("direction");
    struct Candidate{Interface part;std::set<string> names;};
    vector<Candidate> choices;
    for(auto& p:catalog){
        if(!composable(p))continue;
        auto anchor=std::find_if(p.roles.begin(),p.roles.end(),[](const auto& v){
            return v.first!="clk"&&v.first!="rst_n";
        });
        if(anchor==p.roles.end())continue;
        for(auto& [name,dir]:pins){
            const auto at=name.find(anchor->first);
            if(at==string::npos||dir!=anchor->second)continue;
            Interface part{p,name.substr(0,at),name.substr(at+anchor->first.size()),""};
            std::set<string> used;
            bool complete=true;
            for(auto& [role,d]:p.roles){
                if(role=="clk"||role=="rst_n")continue;
                auto actual=qualify(part,role);
                if(!pins.contains(actual)||pins.at(actual)!=d){complete=false;break;}
                used.insert(actual);
            }
            if(complete)choices.push_back({part,used});
        }
    }
    std::stable_sort(choices.begin(),choices.end(),[](auto& a,auto& b){return a.names.size()>b.names.size();});
    std::set<string> used;
    vector<Interface> parts;
    for(auto& candidate:choices){
        if(std::any_of(candidate.names.begin(),candidate.names.end(),[&](auto& pin){return used.contains(pin);}))continue;
        used.insert(candidate.names.begin(),candidate.names.end());
        parts.push_back(candidate.part);
    }
    return parts.size()>1?describeInterfaces(parts):J::array();
}

Match compose(const J& rows,const vector<Profile>& catalog,const J& ports,const Options& opt){
    require(rows.is_array()&&!rows.empty()&&rows.size()<=16,"choose 1 to 16 interfaces");
    Match group;
    group.profile={"composition","多接口组合","","composition",{}};
    vector<string> events;
    std::set<string> used;
    for(auto& row:rows){
        const auto type=row.at("type").get<string>();
        auto def=std::find_if(catalog.begin(),catalog.end(),[&](auto& p){return p.id==type;});
        require(def!=catalog.end()&&composable(*def),"unsupported component "+type);
        Interface unit{*def,row.value("prefix",""),row.value("suffix",""),
                       "u"+std::to_string(group.parts.size())+"_"};
        require(std::regex_match(unit.prefix,std::regex("([a-zA-Z_][a-zA-Z_0-9]{0,39})?"))&&
                std::regex_match(unit.suffix,std::regex("[a-zA-Z_0-9]{0,40}")),"invalid interface prefix or suffix");
        optionalRoles(unit.profile,ports,opt,unit.prefix,unit.suffix,rows.size()==1);
        auto local=opt;
        local.mapping.clear();
        for(auto& [role,dir]:unit.profile.roles){
            const auto key=qualify(unit,role);
            if(opt.mapping.contains(key))local.mapping[role]=opt.mapping.at(key);
            else if(key!=role){
                local.mapping[role]=key;
                for(auto& pin:ports)if(lower(pin.at("name").get<string>())==lower(key))
                    local.mapping[role]=pin.at("name");
            }
        }
        auto instance=match(unit.profile,ports,local);
        for(auto& issue:instance.issues)
            if(!issue.starts_with("unbound input "))group.issues.push_back(unit.tag+issue);
        for(auto& [role,dir]:unit.profile.roles){
            auto key=qualify(unit,role);
            if(group.profile.roles.contains(key)){
                require(role=="clk"||role=="rst_n","duplicate interface role "+key);
                continue;
            }
            group.profile.roles[key]=dir;
            if(!instance.mapped.contains(role))continue;
            auto name=instance.mapped.at(role);
            if(!used.insert(name).second)group.issues.push_back("duplicate binding "+name);
            group.mapped[key]=name;
        }
        events.push_back("("+scoped(unit,unit.profile.event)+")");
        group.parts.push_back(unit);
    }
    for(auto& pin:ports)if(pin.at("direction")!="output"&&!used.contains(pin.at("name").get<string>()))
        group.issues.push_back("unbound input "+pin.at("name").get<string>());
    for(auto& [role,name]:opt.mapping)
        if(!group.profile.roles.contains(role)&&!(role==name&&std::any_of(ports.begin(),ports.end(),
           [&](auto& v){return v.at("direction")=="output"&&v.at("name")==name;})))
            group.issues.push_back("unknown role "+role);
    group.profile.event=join(events," || ");
    return group;
}

void streamFlush(const Profile& p,string& sva,string& rules){
    if(p.roles.contains("flush")&&(p.id=="ready_valid"||combined(p.id))){
        sva=std::regex_replace(sva,std::regex("if \\(!rst_n\\) pending"),"if (!rst_n || flush) pending");
        rules+="\n1 flush_cancel flush => !m_valid\nbin flush_pending flush && pending>0\n";
        rules=std::regex_replace(rules,std::regex("1 hold m_valid && !m_ready => m_valid && \\$stable\\(m_data\\)"),
                                "1 hold m_valid && !m_ready && !flush => flush || (m_valid && $stable(m_data))");
    }
}

string componentRules(const Interface& part,const Options& opt,const string& checks){
    string result;
    for(auto& line:split(checks,'\n')){
        if(line.starts_with('#'))continue;
        auto fields=split(line);
        if(part.profile.id=="ready_valid"&&fields.at(1)=="push"&&opt.rvMode!="registered")continue;
        result+=fields.at(0)+" "+part.tag+fields.at(1)+" "+
            scoped(part,line.substr(fields[0].size()+fields[1].size()+2))+"\n";
    }
    return result;
}

string componentPattern(const Interface& part){
    const auto& p=part.profile;
    const string flag="SVUT_"+p.id;
    string code=resources.at("patterns/"+p.engine+".svh");
    if(p.engine=="apb"||p.id=="axi_lite")
        code+="\n"+resources.at("patterns/"+p.engine+"_csr.svh");
    // Shift the vector/ready sequences per instance to expose crossed lanes.
    if(part.tag!="u0_"){
        const auto offset=std::stoi(part.tag.substr(1))*7;
        for(const string fn:{"vector_at","downstream_ready"})
            code=std::regex_replace(code,std::regex(fn+"\\("),fn+"("+std::to_string(offset)+"+");
    }
    return "`define "+flag+"\n"+scoped(part,code)+"\n`undef "+flag+"\n";
}

string parallelTasks(const vector<string>& names){
    if(names.empty())return "";
    if(names.size()==1)return "        "+names.front()+"();\n";
    string code="        fork\n";
    for(auto& name:names)code+="            begin "+name+"(); end\n";
    return code+"        join\n";
}

string componentStimulus(const Match& m){
    vector<string> setup,payload;
    string code,program;
    for(auto& part:m.parts){
        code+=componentPattern(part);
        if(part.profile.engine=="apb"||part.profile.id=="axi_lite"){
            setup.push_back(part.tag+"exercise");
            program+="            "+part.tag+"program_csr(value);\n";
        }else payload.push_back(part.tag+"exercise");
    }
    code+="    task automatic exercise;\n        logic [1023:0] value;\n"+parallelTasks(setup);
    if(!setup.empty()&&!payload.empty()){
        code+="        for(int epoch=0;epoch<5;epoch++) begin\n"
              "            value=epoch==4?{128{8'h96}}:vector_at(epoch);\n"+program+
              parallelTasks(payload)+"        end\n";
    }else code+=parallelTasks(payload);
    return code+"    endtask\n";
}
