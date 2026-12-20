module frontend_port_tb(
    input int bpc,input int convert,
    input logic [15:0] r,g,b,p3,
    output logic [31:0] y,u,v,lane3
);
    dsce_types_pkg::cfg_t cfg;
    logic [0:3][15:0] pixels;
    logic [0:3][31:0] samples;
    always_comb begin
        cfg='0;cfg.bits_per_component=bpc;cfg.convert_rgb=convert;
        pixels[0]=r;pixels[1]=g;pixels[2]=b;pixels[3]=p3;
    end
    dsce_pixel_frontend dut(.cfg(cfg),.pixels(pixels),.samples(samples));
    assign y=samples[0];assign u=samples[1];assign v=samples[2];assign lane3=samples[3];
endmodule
