    task automatic exercise;
        int limit;
        limit=IS_MIXED ? @LIMIT@ : COUNT;
        for(int i=0;i<limit;i++) begin
            @INPUTS@=IS_MIXED && @WIDTH@<=18 ? @WIDTH@'(i) : @WIDTH@'(vector_at(i));
            tick();
        end
        @INPUTS@='0; tick();
    endtask
