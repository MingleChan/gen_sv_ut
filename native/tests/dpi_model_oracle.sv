// Real generated DPI-C bridge is linked into this independent SV oracle.
// Actual known-value arithmetic only: Verilator is two-state. Raw X/Z is
// separately checked against the simulator's svdpi.h from the native host.
module dpi_model_oracle;
  timeunit 1ns; timeprecision 1ps;
  import "DPI-C" function chandle svut_dpi_create(output int status);
  import "DPI-C" function int svut_dpi_reset(input chandle handle);
  import "DPI-C" function int svut_dpi_step(input chandle handle,input logic[128:0] in_bits,output logic[128:0] out_bits);
  import "DPI-C" function int svut_dpi_destroy(input chandle handle);
  chandle a,b;
  int status;
  logic[128:0] oracle_a,oracle_b;
  task automatic checked_step(input chandle handle,input logic[128:0] value,ref logic[128:0] expected);
    logic[128:0] got;
    expected=expected+value;
    if(svut_dpi_step(handle,value,got)!=0||got!==expected)
      $fatal(1,"F09 actual DPI/SV independent vector differs input=%h expected=%h actual=%h",value,expected,got);
  endtask
  initial begin
    oracle_a='0;oracle_b='0;
    a=svut_dpi_create(status);if(a==null||status!=0)$fatal(1,"create A");
    b=svut_dpi_create(status);if(b==null||status!=0||a==b)$fatal(1,"create B");
    if(svut_dpi_reset(a)!=0||svut_dpi_reset(b)!=0)$fatal(1,"reset");
    checked_step(a,129'h0,oracle_a);
    checked_step(a,129'h0ffffffffffffffffffffffffffffffff,oracle_a);
    checked_step(b,129'h100000000000000000000000000000000,oracle_b);
    checked_step(a,129'h1,oracle_a); // carry through 128 bits
    checked_step(b,129'h1,oracle_b);
    checked_step(a,129'h100000000000000000000000000000000,oracle_a); // wrap 129 bits
    for(int i=0;i<129;i++)begin
      checked_step(a,129'b1<<i,oracle_a);
      checked_step(b,129'b1<<(128-i),oracle_b);
    end
    if(svut_dpi_reset(a)!=0)$fatal(1,"reset one instance");oracle_a='0;
    checked_step(a,129'd17,oracle_a);
    checked_step(b,129'd17,oracle_b);
    if(svut_dpi_destroy(a)!=0||svut_dpi_destroy(b)!=0)$fatal(1,"destroy");
    $display("F09_DPI_SV_ORACLE PASS");$finish;
  end
endmodule
