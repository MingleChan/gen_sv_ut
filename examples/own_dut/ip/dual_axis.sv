module svut_rm(
    input clk, rst_n,
    input video_s_valid, video_s_ready, video_s_last, video_m_valid, video_m_ready, video_m_last,
    input [15:0] video_s_data, video_m_data,
    input [1:0] video_s_keep, video_m_keep,
    input meta_s_valid, meta_s_ready, meta_s_last, meta_m_valid, meta_m_ready, meta_m_last,
    input [15:0] meta_s_data, meta_m_data,
    input [1:0] meta_s_keep, meta_m_keep
);
    integer checks=0;
    logic [18:0] video[$];
    always @(posedge clk) begin
        if (!rst_n) video.delete();
        else begin
            `CHECK(video_s_ready, video.size()==0 || video_m_ready)
            `CHECK(video_m_valid, video.size()!=0)
            if (video_m_valid) begin
                `CHECK({video_m_last,video_m_keep,video_m_data}, video[0])
                if (video_m_ready) void'(video.pop_front());
            end
            if (video_s_valid && video_s_ready)
                video.push_back({video_s_last,video_s_keep,video_s_data});
        end
    end

    logic [18:0] meta[$];
    always @(posedge clk) begin
        if (!rst_n) meta.delete();
        else begin
            `CHECK(meta_s_ready, meta.size()==0 || meta_m_ready)
            `CHECK(meta_m_valid, meta.size()!=0)
            if (meta_m_valid) begin
                `CHECK({meta_m_last,meta_m_keep,meta_m_data}, meta[0])
                if (meta_m_ready) void'(meta.pop_front());
            end
            if (meta_s_valid && meta_s_ready)
                meta.push_back({meta_s_last,meta_s_keep,meta_s_data});
        end
    end
endmodule
