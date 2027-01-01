// Use the same filelist parser and dependency observation as project-ir.
ir::Inputs designInputs(const fs::path& path,const string& top){
    ParseOptions options;
    options.top_module=top;
    auto inputs=ir::discover(path,options,{},false);
    if(top.empty()){
        vector<string> candidates;
        for(const auto& item:module_candidates(inputs.sources,inputs.options))
            if(!item.referenced)candidates.push_back(item.name);
        require(candidates.size()==1,"select --top TOP from: "+join(candidates));
        inputs.options.top_module=candidates.front();
    }
    return inputs;
}

// Archive verbatim sources as well as a relocatable, expanded replay list.
// Never interpret a user's historical absolute filelist as a replay command.
J describeInputs(const ir::Inputs& in,const fs::path& entry,const fs::path& top,const Dict& params){
    J inputs=J::object(),archived=J::object(),order=J::array(),directories=J::array();
    auto common=entry.parent_path();
    auto includePath=[&](const fs::path& file){
        while(!common.empty()){
            auto rel=file.lexically_relative(common);
            if(!rel.empty() && *rel.begin()!="..")return;
            require(common!=common.root_path(),"inputs must be on one filesystem");
            common=common.parent_path();
        }
    };
    for(auto& [file,hash]:in.fingerprints)includePath(file);
    for(auto& dir:in.options.include_dirs)includePath(dir);
    // Keep archive names portable in replay filelists and UVS argv. Only
    // absolute host paths use the native separator on Windows.
    auto relative=[&](const fs::path& f){
        auto name=f.lexically_relative(common).generic_u8string();
        return "tree/"+string(name.begin(),name.end());
    };
    const bool bundle=in.fingerprints.size()>1 || !in.lists.empty();
    for(auto& [file,hash]:in.fingerprints){
        auto key=sv::utf8(file);
        bool list=std::find(in.lists.begin(),in.lists.end(),file)!=in.lists.end();
        string name=bundle?relative(file):sv::utf8(file.filename());
        inputs[key]={{"sha256",hash},{"filelist",list},{"snapshot","source/"+name}};
        archived["source/"+name]=hash;
    }
    string replay="source/"+sv::utf8(entry.filename()),text;
    if(bundle){
        replay="source/replay.f";
        auto token=[&](const string& prefix,const string& name){
            require(name.find_first_of("\"\r\n")==string::npos,"unsupported filelist name");
            text+=prefix+"\""+name+"\"\n";
        };
        for(auto& dir:in.options.include_dirs){token("-I ",relative(dir));directories.push_back(relative(dir));}
        for(auto& def:in.options.defines)token("-D ",def);
        for(auto& file:in.sources)token("",relative(file));
        archived[replay]=sha256(text);
    }
    for(auto& path:in.sources)order.push_back(sv::utf8(path));
    J graph={{"inputs",inputs},{"order",order},{"module",in.options.top_module},{"parameters",params}};
    J links=J::object();
    for(const auto& [name,actual]:in.links)links[sv::utf8(name)]=sv::utf8(actual);
    return {{"links",links},{"source_order",order},{"inputs",inputs},{"input_sha256",sha256(graph.dump())},{"archive",archived},
            {"include_snapshots",directories},{"defines",in.options.defines},{"replay",replay},{"expanded_list",text},{"parameters",params},
            {"top_source",inputs.at(sv::utf8(top)).at("snapshot")}};
}

void archiveInputs(const fs::path& root,const ir::Inputs& in,const J& manifest){
    in.verify();
    for(auto& [file,meta]:manifest.at("inputs").items()){
        auto target=root/sv::path_from_utf8(meta.at("snapshot").get<string>());
        auto data=read(sv::path_from_utf8(file));
        require(sha256(data)==meta.at("sha256").get<string>(),"source changed during snapshot");
        fs::create_directories(target.parent_path());
        write(target,data);
    }
    if(!manifest.at("expanded_list").get<string>().empty()){
        for(auto& dir:manifest.at("include_snapshots"))
            fs::create_directories(root/"source"/sv::path_from_utf8(dir.get<string>()));
        write(root/"source/replay.f",manifest.at("expanded_list").get<string>());
    }
}

void verifyInputs(const J& manifest){
    for(const auto& [entry,target]:manifest.at("links").items())
        require(sv::utf8(fs::canonical(sv::path_from_utf8(entry)))==target.get<string>(),"input target changed: "+entry);
    for(auto& [file,meta]:manifest.at("inputs").items())
        require(sha256_file(sv::path_from_utf8(file))==meta.at("sha256").get<string>(),"input changed: "+file);
    require(sha256_file(sv::path_from_utf8(manifest.at("checker").get<string>()))==
            manifest.at("files").at("user_rm.sv").get<string>(),"checker changed during execution");
}

void fourState(const fs::path& root,const J& plan,const J& manifest,const J& fields,
               const J& flows,const string& totals){
    auto session=root/"session",image=session/"four.vvp";
    vector<string> args={"iverilog","-g2012","-DSVUT_RM_ONLY","-s","tb","-o",sv::utf8(image)};
    for(auto& dir:plan.at("native_source_closure").at("includes"))args.push_back("-I"+dir.get<string>());
    for(auto& def:manifest.at("defines"))args.push_back("-D"+def.get<string>());
    for(auto& src:plan.at("native_source_closure").at("source_order"))args.push_back(src.get<string>());
    write(session/"four-argv.json",J(args).dump(2));
    auto run=[&](const vector<string>& argv,const string& file){
        auto capture=golden::capture_process(argv,session/file,std::chrono::seconds(120),16*1024*1024);
        require(!capture.timeout&&!capture.overflow&&capture.exit_code==0,
                "four-state RM failed; inspect "+file);
    };
    run(args,"four-compile.log");
    run({"vvp",sv::utf8(image)},"four-runtime.log");
    auto log=read(session/"four-runtime.log");
    require(log.find("\n"+totals+"\n")!=string::npos && readFields(log,manifest)==fields && readFlows(log,manifest)==flows,
            "four-state RM totals or field obligations disagree");
}
