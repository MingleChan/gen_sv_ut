module dual_axis(
    input clk, rst_n,
    input video_s_valid, video_s_last, video_m_ready,
    input [15:0] video_s_data,
    input [1:0] video_s_keep,
    output video_s_ready,
    output reg video_m_valid, video_m_last,
    output reg [15:0] video_m_data,
    output reg [1:0] video_m_keep,
    input meta_s_valid, meta_s_last, meta_m_ready,
    input [15:0] meta_s_data,
    input [1:0] meta_s_keep,
    output meta_s_ready,
    output reg meta_m_valid, meta_m_last,
    output reg [15:0] meta_m_data,
    output reg [1:0] meta_m_keep
);
    assign video_s_ready = !video_m_valid || video_m_ready;
    always @(posedge clk) begin
        if (!rst_n) begin
            video_m_valid <= 0;
            video_m_data <= 0;
            video_m_keep <= 0;
            video_m_last <= 0;
        end else if (video_s_ready) begin
            video_m_valid <= video_s_valid;
            if (video_s_valid) begin
                video_m_data <= video_s_data;
                video_m_keep <= video_s_keep;
                video_m_last <= video_s_last;
            end
        end
    end

    assign meta_s_ready = !meta_m_valid || meta_m_ready;
    always @(posedge clk) begin
        if (!rst_n) begin
            meta_m_valid <= 0;
            meta_m_data <= 0;
            meta_m_keep <= 0;
            meta_m_last <= 0;
        end else if (meta_s_ready) begin
            meta_m_valid <= meta_s_valid;
            if (meta_s_valid) begin
                meta_m_data <= meta_s_data;
                meta_m_keep <= meta_s_keep;
                meta_m_last <= meta_s_last;
            end
        end
    end
endmodule
