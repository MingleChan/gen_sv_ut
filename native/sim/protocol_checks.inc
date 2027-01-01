// Emitted inside svut_monitor. An obligation belongs to one sampled edge,
// not to an RM counter. Checking a field twice cannot pay for a later loss.
Dict obligations(const Match& m) {
    const auto& id=m.profile.id;
    Dict due;
    for(const auto& [role,dir]:m.profile.roles)
        if(dir=="output")due[role]="1'b1";
    if(id=="ready_valid" || id=="apb_rv" || id=="axi_lite_rv" || id.starts_with("axis")){
        for(auto pin:{"m_data","m_keep","m_last"})
            if(due.contains(pin))due[pin]="m_valid && m_ready";
    }
    if(id=="fallthrough")due["out_data"]="out_valid && out_ready";
    if(id=="fifo")due["dout"]="!empty";
    if(id=="mac")due["result"]="out_valid";
    if(id=="divider")due["quotient"]=due["remainder"]="done";
    if(id=="start_done")due["result"]="done";
    if(id=="spi_master"){
        due["mosi"]="!cs_n";
        due["rx_data"]="done";
    }
    if(m.profile.engine=="apb"){
        due["pready"]="psel && penable";
        due["pslverr"]="psel && penable && pready";
        due["prdata"]="psel && penable && pready && !pwrite && !pslverr";
    }
    if(m.profile.engine=="axi"){
        for(auto pin:{"rdata","rid","rlast","rresp"})
            if(due.contains(pin))due[pin]="rvalid && rready";
        for(auto pin:{"bid","bresp"})if(due.contains(pin))due[pin]="bvalid && bready";
    }
    if(id=="sram")due["rdata"]="read_due";
    if(id=="ahb_lite")due["hrdata"]="read_due && hready";
    return due;
}

// Reject a direct self-comparison even if it would have produced a check
// at every required edge. A reference algorithm still needs independent review.
void checkOperands(sv::View text){
    for(size_t i=0;i<text.size();){
        auto end=sv::skip_literal(text,i);
        if(end!=i){i=end;continue;}
        if(text[i++]!='`'||sv::identifier(text,i)!="CHECK")continue;
        i=sv::skip_space(text,i+5);
        if(i==text.size()||text[i]!='(')continue;
        auto args=sv::split(sv::balanced(text,i));
        if(args.size()==2)
            require(sv::normalized(args[0])!=sv::normalized(args[1]),"checker compares a signal with itself: "+string(args[0]));
    }
}

string fieldMonitor(const Match& m,const string& checker,const J& manifest){
    auto due=obligations(m);
    string decl,mark,sample,count,finish;
    if(m.profile.id=="sram"||m.profile.id=="ahb_lite"){
        decl+="    bit read_due;\n    always @(posedge clk) if (!rst_n) read_due<=0; else ";
        decl+=m.profile.id=="sram"?"read_due<=!we;\n":"if (hready) read_due<=hsel && htrans[1] && !hwrite;\n";
    }
    // Only credit complete port references, including simple concatenations.
    // Complex expressions on internal RM variables are additional assertions.
    std::regex concat(R"(`CHECK\s*\(\s*(\{\s*\w+(?:\s*,\s*\w+)*\s*\})\s*,)");
    std::set<string> groups;
    for(std::sregex_iterator i(checker.begin(),checker.end(),concat),end;i!=end;++i)
        groups.insert(i->str(1));
    for(auto& [pin,when]:due){
        auto n="audit_"+pin;
        decl+="    time "+n+"_at=0;\n    bit "+n+"_due;\n    integer "+n+"_need=0, "+n+"_ok=0;\n";
        string test="field==\""+pin+"\"";
        for(const auto& group:groups){
            if(group.find_first_of("\r\n")!=string::npos)continue;
            if(std::regex_search(group,std::regex("\\b"+pin+"\\b")))test+=" || field==\""+group+"\"";
        }
        if(manifest.at("checker_inputs").contains(pin))
            mark+="        if ("+test+") "+n+"_at=$time;\n";
        sample+="        "+n+"_due=rst_n && ("+when+");\n";
        count+="        if ("+n+"_due) begin\n"
               "            "+n+"_need++;\n"
               "            if ("+n+"_at==audit_edge) "+n+"_ok++;\n"
               "            else if (!missed) begin\n"
               "                missed=1; show_window();\n"
               "                $display(\"SVUT_SKIP "+pin+" t=%0t cycle=%0d transfer=%0d\",audit_edge,cycles,transfers);\n"
               "            end\n"
               "        end\n";
        finish+="        $display(\"SVUT_FIELD "+pin+" required=%0d checked=%0d\","
                 +n+"_need,"+n+"_ok);\n";
    }
    return decl+"    bit missed;\n    time audit_edge;\n"
        "    task automatic mark(input string field);\n"+mark+"    endtask\n"
        "    always @(posedge clk) begin\n        audit_edge=$time;\n"+sample+"    end\n"
        "    always @(negedge clk) begin\n"+count+"    end\n"
        "    task automatic audit;\n"+finish+
        "        if (missed) $fatal(1,\"SKIP mandatory output comparison missing\");\n"
        "    endtask\n";
}

J readFields(const string& log,const J& manifest){
    J result=J::object();
    std::regex row(R"((?:^|\n)SVUT_FIELD (\w+) required=(\d+) checked=(\d+))");
    for(std::sregex_iterator i(log.begin(),log.end(),row),end;i!=end;++i){
        auto name=i->str(1);
        auto n=std::stoul(i->str(2)),ok=std::stoul(i->str(3));
        require(!result.contains(name)&&manifest.at("obligations").contains(name)&&ok==n,
                "invalid or incomplete field audit: "+name);
        result[name]={{"required",n},{"checked",ok},{"missed",n-ok}};
    }
    require(result.size()==manifest.at("obligations").size(),"missing field audit");
    return result;
}
