    task automatic exercise;
        int waiting, bits_n, limit;
        bits_n=$bits(numerator)+$bits(denominator);
        limit=(IS_MIXED && bits_n<=16)?(1<<bits_n):COUNT;
        for (int i=0;i<limit;i++) begin
            if(IS_MIXED && bits_n<=16)
                {denominator,numerator}=$bits({numerator,denominator})'(i);
            else {denominator,numerator}=$bits({numerator,denominator})'(vector_at(i));
            start=1; tick(); start=0; waiting=0;
            while(!done) begin
                guard(waiting);
                start=(IS_EXCEPTION || IS_MIXED) && waiting==2 && busy;
                if(start) begin denominator=0; numerator=~numerator; end
                tick(); waiting++;
            end
            start=0;
            repeat(bubbles(i)) tick();
        end
        repeat(2) tick();
    endtask
