// Emitted inside svut_monitor. An obligation belongs to one sampled edge,
// not to an RM counter. Checking a field twice cannot pay for a later loss.
Dict obligations(const Match& m) {
    const auto& id=m.profile.id;
    Dict due;
    for(const auto& [role,dir]:m.profile.roles)
        if(dir=="output")due[role]="1'b1";
    if(id=="ready_valid" || id=="apb_rv" || id=="axi_lite_rv" || id.starts_with("axis")){
        for(auto pin:{"m_data","m_keep","m_last","m_parity"})
            if(due.contains(pin))due[pin]="m_valid && m_ready";
    }
    if(id=="fallthrough")due["out_data"]="out_valid && out_ready";
    if(id=="fifo"||id=="async_fifo")due["dout"]="!empty";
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
    for(auto& part:m.parts){
        Match single;
        single.profile=part.profile;
        for(auto& [role,condition]:obligations(single))
            due[qualify(part,role)]=scoped(part,condition);
    }
    return due;
}

// Reduce only syntactically transparent expressions. Do not infer anything
// about temporal logic, queues or arbitrary reference algorithms.
string operand(sv::View expr,const J& widths){
    expr=sv::trim(expr);
    while(expr.starts_with('(')){
        size_t pos=0;
        auto body=sv::balanced(expr,pos);
        if(pos!=expr.size())break;
        expr=sv::trim(body);
    }
    auto name=sv::normalized(expr);
    name.erase(std::remove_if(name.begin(),name.end(),[](char c){return c==' '||c=='\t';}),name.end());
    const auto start=name.find('[');
    const auto pin=name.substr(0,start);
    if(start!=string::npos && widths.contains(pin) &&
        name.substr(start)=="["+std::to_string(widths.at(pin).get<int>()-1)+":0]")return pin;
    return name;
}

void checkOperands(const string& text,const J& widths){
    // Continuous aliases only. A procedural assignment may hold a previous
    // transaction and must not be treated as a combinational wire.
    static const std::regex wire(R"(\b(?:assign|wire(?:\s+(?:logic|signed))?(?:\s*\[[^\];]+\])?)\s+(\w+)\s*=\s*([^;]+);)");
    Dict aliases;
    for(std::sregex_iterator it(text.begin(),text.end(),wire),end;it!=end;++it)
        aliases[it->str(1)]=operand(it->str(2),widths);
    auto canonical=[&](sv::View expr){
        auto name=operand(expr,widths);
        std::set<string> visited;
        // Simple no-op masks, including a sized all-ones constant, convey
        // no independent expected value. Keep legitimate subsets distinct.
        static const std::regex identity(R"(^([a-zA-Z_]\w*)(&'1|[|^](?:'0|0)|&([0-9]+)'[hH]([fF]+))$)");
        while(visited.insert(name).second){
            if(aliases.contains(name)){name=aliases.at(name);continue;}
            std::smatch parts;
            if(!std::regex_match(name,parts,identity)||!widths.contains(parts.str(1)))break;
            int width=widths.at(parts.str(1)).get<int>();
            if(parts[3].matched&&(parts.str(3)!=std::to_string(width)||4*parts.length(4)<width))break;
            name=parts.str(1);
        }
        return name;
    };
    for(size_t i=0;i<text.size();){
        auto end=sv::skip_literal(text,i);
        if(end!=i){i=end;continue;}
        if(text[i++]!='`'||sv::identifier(text,i)!="CHECK")continue;
        i=sv::skip_space(text,i+5);
        if(i==text.size()||text[i]!='(')continue;
        auto args=sv::split(sv::balanced(text,i));
        if(args.size()==2)
            require(canonical(args[0])!=canonical(args[1]),"checker compares a signal with itself: "+string(args[0]));
    }
}

string fieldMonitor(const Match& m,const string& checker,const J& manifest,const string& flowReport){
    auto due=manifest.at("obligations").get<Dict>();
    string decl,mark,primary,primaryCount,secondary,secondaryCount,finish;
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
        bool readDomain=m.profile.id=="async_fifo"&&(pin=="dout"||pin=="empty");
        auto& sample=readDomain?secondary:primary;
        auto& count=readDomain?secondaryCount:primaryCount;
        const string edge=readDomain?"read_edge":"audit_edge";
        decl+="    time "+n+"_at=0;\n    bit "+n+"_due;\n    integer "+n+"_need=0, "+n+"_ok=0;\n";
        string test="field==\""+pin+"\"";
        if(manifest.at("checker_inputs").contains(pin)){
            const std::regex slice("`CHECK\\s*\\(\\s*("+pin+"\\s*\\[\\s*\\d+\\s*:\\s*\\d+\\s*\\])\\s*,");
            for(std::sregex_iterator it(checker.begin(),checker.end(),slice),end;it!=end;++it)
                if(operand(it->str(1),manifest.at("checker_inputs"))==pin||
                   operand(it->str(1),manifest.at("checker_inputs"))==manifest.at("slices").value(pin,""))
                    test+=" || field==\""+it->str(1)+"\"";
        }
        for(const auto& group:groups){
            if(group.find_first_of("\r\n")!=string::npos)continue;
            if(std::regex_search(group,std::regex("\\b"+pin+"\\b")))test+=" || field==\""+group+"\"";
        }
        if(manifest.at("checker_inputs").contains(pin))
            mark+="        if ("+test+") "+n+"_at=$time;\n";
        if(manifest.at("checks").contains(pin))
            sample+="        if (rst_n && (^( "+when+" ))===1'bx) $fatal(1,\"UNKNOWN validity "+pin+"\");\n";
        sample+="        "+n+"_due=rst_n && ("+when+");\n";
        count+="        if ("+n+"_due) begin\n"
               "            "+n+"_need++;\n"
               "            if ("+n+"_at=="+edge+") "+n+"_ok++;\n"
               "            else if (!missed) begin\n"
               "                missed=1; show_window();\n"
               "                $display(\"SVUT_SKIP "+pin+" t=%0t cycle=%0d transfer=%0d\","+edge+",cycles,transfers);\n"
               "            end\n"
               "        end\n";
        finish+="        $display(\"SVUT_FIELD "+pin+" required=%0d checked=%0d\","
                 +n+"_need,"+n+"_ok);\n";
    }
    string readAudit;
    if(!secondary.empty())
        readAudit="    time read_edge;\n    always @(posedge rclk) begin\n        read_edge=$time;\n"+secondary+
            "    end\n    always @(negedge rclk) begin\n"+secondaryCount+"    end\n";
    return decl+"    bit missed;\n    time audit_edge;\n"
        "    task automatic mark(input string field);\n"+mark+"    endtask\n"
        "    always @(posedge clk) begin\n        audit_edge=$time;\n"+primary+"    end\n"
        "    always @(negedge clk) begin\n"+primaryCount+"    end\n"+readAudit+
        "    task automatic audit;\n"+flowReport+finish+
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
