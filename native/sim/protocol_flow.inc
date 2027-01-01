// Credits originate at the input handshake. RV counts words, AXI-Stream
// counts complete packets, including width conversion. Reset and flush
// terminate an epoch; the final testbench reset is never a cancellation.
struct FlowAudit {
    string counters, show, drain;
    J channels=J::object();
};

FlowAudit flowAudit(const Match& m){
    FlowAudit audit;
    vector<Interface> parts=m.parts;
    if(parts.empty())parts.push_back({m.profile,"","",""});
    for(const auto& part:parts){
        const auto& p=part.profile;
        bool frames=p.id=="axis"||p.id=="axis_width";
        if(!frames&&!combined(p.id)&&p.id!="ready_valid")continue;
        auto channel=qualify(part,"m_data");
        audit.channels[channel]=frames?"packet":"word";
        const auto prefix="flow_"+channel;
        string take=scoped(part,"s_valid && s_ready"),give=scoped(part,"m_valid && m_ready");
        if(frames){take+=" && "+qualify(part,"s_last");give+=" && "+qualify(part,"m_last");}
        auto reset=p.roles.contains("flush")?"!rst_n || "+qualify(part,"flush"):"!rst_n";
        auto accepted=prefix+"_in",retired=prefix+"_out",cancelled=prefix+"_cancel";
        const auto balance=accepted+"-"+retired+"-"+cancelled;
        audit.counters+="    integer "+accepted+"=0, "+retired+"=0, "+cancelled+"=0;\n"
            "    always @(posedge clk) begin\n"
            "        if ("+reset+") "+cancelled+" <= "+accepted+"-"+retired+";\n"
            "        else begin\n"
            "            if ("+take+") "+accepted+" <= "+accepted+"+1;\n"
            "            if ("+give+") "+retired+" <= "+retired+"+1;\n"
            "        end\n    end\n";
        audit.show+="        $display(\"SVUT_FLOW "+channel+" accepted=%0d delivered=%0d cancelled=%0d\","
                     +accepted+","+retired+","+cancelled+");\n";
        audit.drain+="        if (("+balance+")!=0) begin show_window(); "
            "$fatal(1,\"FLOW "+channel+" expected=%0d got=%0d\","+accepted+"-"+cancelled+","+retired+"); end\n";
    }
    return audit;
}

J readFlows(const string& log,const J& manifest){
    J result=J::object();
    static const std::regex row(R"((?:^|\n)SVUT_FLOW (\w+) accepted=(\d+) delivered=(\d+) cancelled=(\d+))");
    for(std::sregex_iterator it(log.begin(),log.end(),row),end;it!=end;++it){
        auto pin=it->str(1);
        auto accepted=std::stoul(it->str(2)),retired=std::stoul(it->str(3)),cancelled=std::stoul(it->str(4));
        require(accepted==retired+cancelled&&!result.contains(pin),"incomplete transaction ledger: "+pin);
        result[pin]={{"unit",manifest.at("flows").at(pin)},{"accepted",accepted},
                     {"delivered",retired},{"cancelled",cancelled}};
    }
    require(result.size()==manifest.at("flows").size(),"missing transaction ledger");
    return result;
}
