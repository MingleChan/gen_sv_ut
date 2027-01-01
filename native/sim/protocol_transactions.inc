// Transactions are data. Validate them against the bound interface and emit
// calls to the same drivers used by the default regression.
std::uint64_t number(const J& row,const string& key,std::uint64_t limit,std::uint64_t fallback=0){
    if(!row.contains(key))return fallback;
    const auto& field=row.at(key);
    auto value=field.is_string()?field.get<string>():field.dump();
    const bool hex=value.starts_with("0x")||value.starts_with("0X");
    std::uint64_t result=0;
    auto end=value.data()+value.size();
    auto parsed=std::from_chars(value.data()+(hex?2:0),end,result,hex?16:10);
    require(parsed.ec==std::errc{}&&parsed.ptr==end&&result<=limit,"invalid or out of range "+key+": "+value);
    return result;
}

string transactions(const Match& m,const Options& opt,const std::map<string,int>& widths,string& stimulus){
    vector<Interface> channels=m.parts;
    if(channels.empty())channels.push_back({m.profile,"","",""});
    auto flush=[](const Interface& part){
        return part.profile.roles.contains("flush") && (part.profile.id=="ready_valid"||combined(part.profile.id));
    };
    if(opt.steps.empty()&&std::none_of(channels.begin(),channels.end(),flush))return "";
    string calls;
    std::set<string> helpers;
    auto emit=[&](const J& step){
        require(step.is_object(),"transaction must be an object");
        for(auto& [key,value]:step.items())
            require(std::set<string>{"op","index","value","address","cycles","lanes"}.contains(key),"unknown transaction field "+key);
        auto index=number(step,"index",channels.size()-1);
        const auto& part=channels.at(index);
        const auto& profile=part.profile;
        const auto& id=profile.id;
        string op=step.at("op").get<string>();
        auto cycles=std::to_string(number(step,"cycles",65536,1));
        auto width=[&](const string& name){return widths.at(qualify(part,name));};
        auto literal=[&](const string& field,int bits){
            auto limit=bits>=64?UINT64_MAX:(std::uint64_t(1)<<bits)-1;
            return std::to_string(bits)+"'d"+std::to_string(number(step,field,limit));
        };
        string code;
        if(op=="wait")code="repeat("+cycles+") tick();";
        else if(op=="reset"){
            require(cycles!="0","reset needs a positive cycle count");
            code="rst_n=0; repeat("+cycles+") tick(); rst_n=1; tick();";
        }else if(op=="exercise")code=part.tag+"exercise();";
        else if(op=="parallel")code="exercise();";
        else if(op=="send"||op=="stall"||op=="flush"||op=="cancel"){
            require(id=="ready_valid"||id=="axis"||id=="axis_width"||combined(id),"select a stream for "+op);
            if(op=="flush")require(profile.roles.contains("flush"),"flush input required");
            if(op=="stall")require(cycles!="0","stall needs a positive cycle count");
            if(helpers.insert(part.tag+"send_word").second){
                string flags,end;
                auto feature=[&](const string& name){
                    flags+="`define SVUT_"+name+"\n";
                    end+="`undef SVUT_"+name+"\n";
                };
                if(id.starts_with("axis"))feature("frame");
                if(id=="axis")feature("axis");
                if(profile.roles.contains("flush"))feature("flush");
                stimulus+="\n"+flags+scoped(part,resources.at("patterns/word.svh"))+end;
            }
            const string cancel=op=="flush"?"1":op=="cancel"?"2":"0";
            code=part.tag+"send_word("+literal("value",width("s_data"))+", "+(op=="send"?"0":cycles)+", "+cancel+");";
        }else if(op=="write"||op=="read"){
            require(profile.engine=="apb","select an APB interface for "+op);
            if(helpers.insert(part.tag+"bus_access").second){
                const bool mask=profile.roles.contains("pstrb");
                const string body=scoped(part,resources.at("patterns/access.svh"));
                stimulus+="\n"+(mask?"`define SVUT_apb4\n"+body+"`undef SVUT_apb4\n":body);
            }
            auto lanes=(1u<<(width("pwdata")/8))-1;
            auto mask=number(step,"lanes",lanes,lanes);
            require(mask==lanes||profile.roles.contains("pstrb"),"partial writes require PSTRB");
            require(number(step,"address",UINT64_MAX)%(width("pwdata")/8)==0,"unaligned APB address");
            code=part.tag+"bus_access("+(op=="write"?"1":"0")+", "+literal("address",width("paddr"))+
                ", "+literal("value",width("pwdata"))+", "+std::to_string(mask)+");";
        }else if(op=="program"){
            require(profile.engine=="apb"||profile.id=="axi_lite"||combined(id),"select APB or AXI-Lite for program");
            if(!combined(id)&&part.tag.empty()&&helpers.insert("program_csr").second)
                stimulus+="\n"+resources.at("patterns/"+profile.engine+"_csr.svh");
            code=part.tag+"program_csr("+literal("value",width(profile.engine=="apb"?"pwdata":"wdata"))+");";
        }else if(op=="fill"||op=="drain"){
            require(id=="fifo","select a FIFO for "+op);
            const bool fill=op=="fill";
            code=scoped(part,string("push=")+(fill?"1; pop=0;":"0; pop=1;")+
                " repeat(DEPTH+2) begin din=~din; tick(); end push=0; pop=0; tick();");
        }else require(false,"unknown transaction "+op);
        return "        $display(\"SVUT_STEP "+std::to_string(index)+" "+op+" t=%0t\",$time);\n        "+code+"\n";
    };
    for(const auto& step:opt.steps)calls+=emit(step);
    if(!opt.planOnly){
        calls+="        exercise();\n";
        for(size_t index=0;index<channels.size();++index)
            if(flush(channels[index]))calls+=emit(J{{"index",index},{"op","flush"},{"value",1},{"cycles",2}});
    }
    return calls;
}

// Every proposed step is executable and editable. Existing coverage point
// identities remain authoritative when comparing a parent and its child.
J directedSteps(const J& manifest,const string& gap){
    J steps=J::array();
    auto profile=manifest.at("profile").get<string>();
    auto interfaces=manifest.at("interfaces");
    size_t index=0;
    if(!interfaces.empty()){
        for(;index<interfaces.size();++index)
            if(gap.find("_u"+std::to_string(index)+"_")!=string::npos)break;
        if(index==interfaces.size())return steps;
        profile=interfaces.at(index).at("type");
    }
    auto width=[&](string role){
        if(!interfaces.empty()){
            auto& part=interfaces.at(index);
            role=part.at("prefix").get<string>()+role+part.at("suffix").get<string>();
        }
        const auto& pin=manifest.at("bindings").at(role);
        for(const auto& port:manifest.at("ports"))if(port.at("name")==pin)return port.at("width").get<int>();
        throw std::runtime_error("missing binding "+role);
    };
    auto add=[&](const string& op,std::uint64_t value=0,unsigned cycles=1){
        steps.push_back({{"op",op},{"index",index},{"value",value},{"cycles",cycles}});
    };
    auto has=[&](const string& s){return gap.find(s)!=string::npos;};
    if(has("reset_valid"))add("reset",0,3);
    else if(profile=="ready_valid"||profile=="axis"||profile=="axis_width"||combined(profile)){
        if(combined(profile)){
            unsigned data=0x96;
            if(gap.starts_with("bin_config_")&&gap.size()==13)
                std::from_chars(gap.data()+11,gap.data()+13,data,16);
            add("program",data);
        }
        const int bits=width("s_data");
        const auto mask=bits>=64?UINT64_MAX:(std::uint64_t(1)<<bits)-1;
        if(has("reset_inflight"))add("cancel",1,2);
        else if(has("flush_cancel")||has("flush_pending"))add("flush",1,2);
        else if(has("stall")||has("hold"))add("stall",1,7);
        else if(has("toggle")){
            add("send",0);
            add("send",mask);
            add("send",0);
        }else add("send",0x39&mask);
    }else if(profile=="fifo"){
        if(!has("empty"))add("fill");
        add("drain");
    }else if(profile=="apb3"||profile=="apb4"){
        auto base=manifest.at("base").get<unsigned>();
        if(has("err")){
            auto bits=std::min(32,width("paddr"));
            auto alignment=width("pwdata")/8;
            if((1u<<(bits-1))>=unsigned(alignment))base|=1u<<(bits-1);
        }
        for(auto mode:{"write","read"})
            steps.push_back({{"op",mode},{"index",index},{"address",base},{"value",0x96}});
    }
    return steps;
}
