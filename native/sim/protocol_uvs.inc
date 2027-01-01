// UVS is launched directly. The working directory is a fresh, private
// session. No shell, makefile, Python runtime, or fallback simulator.
J uvsPlan(const J& manifest){
    vector<string> compile={"uvs","-sv","-top","tb","-timescale","1ns/1ps","-include",".."};
    for(const auto& dir:manifest.at("include_snapshots"))
        compile.insert(compile.end(),{"-include","../source/"+dir.get<string>()});
    for(const auto& def:manifest.at("defines"))
        compile.insert(compile.end(),{"-define",def.get<string>()});
    for(const string path:manifest.at("source_order"))
        compile.push_back("../"+manifest.at("inputs").at(path).at("snapshot").get<string>());
    compile.insert(compile.end(),{"../tb.sv","-ddb","-usdbon","-cov","stmt,cond,tgl,fsm,assert,group",
                                  "-covdir","uvs.cdb","-o","uvsim"});
    return {{"compile",compile},{"run",{"uvsim","-fixed_seed",std::to_string(manifest.at("config").at("seed").get<int>()),
             "-usdb=all","+usdbfile=wave.usdb","-cov","stmt,cond,tgl,fsm,assert,group","+covdir=uvs.cdb"}},
            {"wave",{"uvd","-d","<design.ddb>","-u","wave.usdb"}},{"coverage",{"uvd","-ucdb","uvs.cdb"}}};
}

// Observe the same cover properties on the simulator. A missing counter
// (for example, disabled SVA or a missing bind) invalidates the result.
string uvsCounters(const string& functional){
    string counters,properties,report;
    std::istringstream input(functional);
    for(string line;std::getline(input,line);){
        auto start=line.find_first_not_of(" \t"),colon=line.find(':');
        require(start!=string::npos&&colon>start&&colon!=string::npos&&line.ends_with(";"),"invalid cover property");
        string name=line.substr(start,colon-start);
        auto counter="hits_"+name;
        counters+="    integer "+counter+"=0;\n";
        properties+=line.substr(0,line.size()-1)+" begin "+counter+"++; end\n";
        report+="        $display(\"SVUT_COVER "+name+" %0d\","+counter+");\n";
    }
    // A two-state compile can make every X/Z check vacuous. Probe an
    // actual four-state variable in the same bind as the counters.
    return counters+properties+"    logic svut_x_probe = 1'bx;\n"
        "    task automatic print_coverage;\n"
        "        if ($isunknown(svut_x_probe)) $display(\"SVUT_4STATE OBSERVED\");\n"
        +report+"    endtask\n";
}

J runUvs(const fs::path& root,const J& manifest,const Options& opt){
    auto dir=root/"session";
    require(fs::create_directory(dir),"choose a fresh UVS run directory");
    auto compiler=sv::path_from_utf8(opt.uvs);
    require(compiler.is_absolute()&&fs::is_regular_file(compiler),"provide --uvs with an absolute path to UVS");
    compiler=fs::canonical(compiler);
    auto plan=uvsPlan(manifest);
    require(read(root/"uvs.json")==plan.dump(2)+"\n","UVS plan changed");
    auto verify=[&]{
        verifyInputs(manifest);
        for(auto key:{"archive","files"})for(const auto& [name,hash]:manifest.at(key).items())
            require(sha256_file(root/sv::path_from_utf8(name))==hash.get<string>(),"UVS snapshot changed: "+name);
    };
    auto compile=plan.at("compile").get<vector<string>>(),run=plan.at("run").get<vector<string>>();
    compile.front()=sv::utf8(compiler);
    auto image=dir/"uvsim";
#ifdef _WIN32
    image+=".exe";
    compile.back()="uvsim.exe";
#endif
    run.front()=sv::utf8(image);
    J receipt={{"backend","UVS"},{"formal_signoff",false},{"compile",compile},{"run",run},
               {"input_sha256",manifest.at("input_sha256")},{"files",manifest.at("files")}};
    write(dir/"manifest.json",receipt.dump(2)+"\n");
    // This function runs only in the single-use protocol CLI child. Restore
    // the working directory even on cancellation or compiler failure.
    struct Restore {
        fs::path prior=fs::current_path();
        ~Restore(){std::error_code ignored;fs::current_path(prior,ignored);}
    } restore;
    fs::current_path(dir);
    auto launch=[&](const vector<string>& argv,const string& file){
        verify();
        auto result=golden::capture_process(argv,dir/file,std::chrono::minutes(10),16*1024*1024);
        verify();
        require(!result.timeout&&!result.overflow&&result.exit_code==0&&!golden::cancelled(),
                "UVS failed or cancelled; inspect session/"+file);
        auto text=read(dir/file);
        static const std::regex error(R"((^|\n)\s*(?:\**\s*)?(?:\[(?:ERROR|FATAL|FAIL)\]|(?:error|fatal)(?:\s*[:\[-]|\s+[^0-9])|(?:uvm_error|uvm_fatal)\s*:\s*[1-9])|assertion failed|SVUT_SKIP )",std::regex::icase);
        require(!std::regex_search(text,error),"UVS reported a failure in "+file);
        return text;
    };
    launch(compile,"compile.log");
    require(fs::is_regular_file(image)&&!fs::is_symlink(image),"UVS did not produce uvsim");
    auto log=launch(run,"runtime.log");
    J covers=J::array();
    const std::regex counter(R"(^SVUT_COVER (\w+) ([0-9]+)$)");
    std::istringstream lines(log);
    int complete=0,observed=0;
    for(string line;std::getline(lines,line);){
        if(line.ends_with('\r'))line.pop_back();
        if(line=="SVUT_4STATE OBSERVED"&&complete==0)++observed;
        if(line.starts_with("RM_PASS ")){
            static const std::regex pass(R"(^RM_PASS checks=[1-9]\d* transfers=[1-9]\d* cycles=[1-9]\d*$)");
            require(std::regex_match(line,pass),"malformed UVS completion");
            ++complete;
        }
        if(!line.starts_with("SVUT_COVER "))continue;
        std::smatch m;
        require(complete==0&&std::regex_match(line,m,counter),"malformed UVS coverage");
        auto count=std::stoull(m.str(2));
        require(count<=UINT32_MAX,"overflow in UVS coverage");
        covers.push_back({{"name",m.str(1)},{"count",count}});
    }
    require(complete==1&&covers.size()==manifest.at("expected").size(),"UVS completion or SVA counters missing");
    require(observed==1,"UVS four-state probe missing or repeated");
    receipt["four_state_probe"]="OBSERVED";
    receipt["runtime_sha256"]=sha256_file(dir/"runtime.log");
    receipt["compile_sha256"]=sha256_file(dir/"compile.log");
    receipt["wave_available"]=fs::is_regular_file(dir/"wave.usdb");
    receipt["cdb_available"]=fs::exists(dir/"uvs.cdb");
    write(dir/"result.json",receipt.dump(2)+"\n");
    return {{"user_covers",covers},{"summary",J::object()}};
}
