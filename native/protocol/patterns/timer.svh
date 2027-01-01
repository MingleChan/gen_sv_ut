    task automatic exercise;
        for(int n=0;n<COUNT;n++) begin
            load=1;enable=1;periodic=n[0];preset=$bits(preset)'(n);tick();
            load=0;
            for(int j=0;j<2*(int'(preset)+2);j++) begin
                enable=downstream_ready(j); tick();
            end
        end
    endtask
