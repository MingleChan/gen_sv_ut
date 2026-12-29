#include "sim/event_values.hpp"
#include "event_value_fixture.hpp"
#include <array>
#include <iostream>
#include <stdexcept>
#include <tuple>

#define CHECK(c) do{if(!(c)){std::cerr<<__LINE__<<" check failed: "<<#c<<'\n';return 1;}}while(false)
int main(int argc,char** argv) {
    using namespace svut::event_values;
    using d03_fixture::event;
    CHECK(argc==2);
    // Independent oracle constants 2^(width-1), generated using integer
    // arithmetic in Python, not by the D03 formatter.
    const std::array<std::tuple<unsigned,const char*,const char*>,9> widths={{
        {1,"-1","0"},
        {3,"-4","3"},
        {7,"-64","63"},
        {9,"-256","255"},
        {33,"-4294967296","4294967295"},
        {65,"-18446744073709551616","18446744073709551615"},
        {128,"-170141183460469231731687303715884105728","170141183460469231731687303715884105727"},
        {257,"-115792089237316195423570985008687907853269984665640564039457584007913129639936","115792089237316195423570985008687907853269984665640564039457584007913129639935"},
        {1024,"-89884656743115795386465259539451236680898848947115328636715040578866337902750481566354238661203768010560056939935696678829394884407208311246423715319737062188883946712432742638151109800623047059726541476042502884419075341171231440736956555270413618581675255342293149119973622969239858152417678164812112068608","89884656743115795386465259539451236680898848947115328636715040578866337902750481566354238661203768010560056939935696678829394884407208311246423715319737062188883946712432742638151109800623047059726541476042502884419075341171231440736956555270413618581675255342293149119973622969239858152417678164812112068607"},
    }};
    for(const auto& [width,negative,positiveMax]:widths) {
        const std::string zero(width,'0'),high="1"+std::string(width-1,'0'),mask(width,'1');
        const auto view=analyze(event(width,zero,high,mask));
        CHECK(view.state==State::ready&&view.width==width&&view.bits.size()==width);
        CHECK(view.bits.front().position==0&&view.bits.back().position==width-1);
        CHECK(view.bits.back().state==BitState::known_difference);
        CHECK(view.bits.back().actual=='1'&&view.bits.back().expected=='0'&&view.bits.back().mask=='1');
        CHECK(view.counts.selected==width&&view.counts.known_difference==1&&
              view.counts.known_equal==width-1&&view.counts.raw_known_difference==1);
        CHECK(view.counts.raw_unknown==0&&view.counts.masked==0);
        auto bin=format(view,Operand::actual,Format::binary);
        CHECK(bin.state==FormatState::available&&bin.text=="0b"+high&&bin.left_padding==0&&bin.width==width);
        auto hex=format(view,Operand::actual,Format::hex);
        const auto digit="1248"[(width-1)%4];
        CHECK(hex.state==FormatState::available&&hex.text=="0x"+std::string(1,digit)+std::string((width-1)/4,'0'));
        CHECK(hex.left_padding==(4-width%4)%4&&hex.width==width);
        auto decimal=format(view,Operand::actual,Format::signed_decimal);
        CHECK(decimal.state==FormatState::available&&decimal.text==negative&&decimal.width==width);
        CHECK(format(view,Operand::expected,Format::signed_decimal).text=="0");
        CHECK(format(view,Operand::actual,Format::signed_q,width).text=="-0.5");
        CHECK(format(view,Operand::actual,Format::signed_q,width-1).text=="-1");
        CHECK(format(view,Operand::actual,Format::signed_q,width+1).state==FormatState::invalid);
        const std::string ones(width,'1');
        const auto signedOnes=analyze(event(width,zero,ones,mask));
        CHECK(format(signedOnes,Operand::actual,Format::signed_decimal).text=="-1");
        CHECK(format(view,Operand::actual,Format::unsigned_decimal).text==std::string(negative+1));
        const std::string signMax="0"+std::string(width-1,'1');
        auto maximum=analyze(event(width,signMax,signMax,mask,"MATCH"));
        CHECK(format(maximum,Operand::actual,Format::signed_decimal).text==positiveMax);
        CHECK(format(maximum,Operand::actual,Format::unsigned_decimal).text==positiveMax);

        // Each mandatory width is independently exercised with selected and
        // masked unknown bits, plus a known difference where W >= 3.
        if(width==1){
            auto single=analyze(event(width,"x","z","1","UNKNOWN"));
            CHECK(single.counts.unknown==1&&single.counts.raw_unknown==1&&single.counts.known_difference==0);
            CHECK(format(single,Operand::actual,Format::unsigned_decimal).state==FormatState::unknown_value);
        }else{
            auto x=zero,z=zero;
            x[0]='x';z[0]='z';z[1]='1';x.back()='x';z.back()='x';
            auto selecting=analyze(event(width,x,z,mask,"UNKNOWN"));
            CHECK(selecting.counts.unknown==2&&selecting.counts.known_difference==1);
            auto exclude=mask;exclude[0]='0';exclude.back()='0';
            auto masking=analyze(event(width,x,z,exclude,"DIFF"));
            CHECK(masking.counts.unknown==0&&masking.counts.masked_unknown==2&&masking.counts.known_difference==1);
            CHECK(format(masking,Operand::actual,Format::unsigned_decimal).state==FormatState::unknown_value);
            CHECK(format(masking,Operand::expected,Format::signed_decimal).state==FormatState::unknown_value);
            CHECK(format(masking,Operand::actual,Format::signed_q,width-1).text.empty());
        }
    }
    const auto mixed=analyze(event(9,"1xz0010xz","0zx1011x0","101101010","UNKNOWN"));
    CHECK(mixed.width==9&&mixed.bits.size()==9);
    CHECK(mixed.counts.known_difference==2&&mixed.counts.known_equal==1&&mixed.counts.unknown==2);
    CHECK(mixed.counts.selected==5&&mixed.counts.masked==4&&mixed.counts.raw_known_difference==3);
    CHECK(mixed.counts.raw_unknown==4&&mixed.counts.masked_unknown==2&&mixed.counts.masked_known_difference==1);
    CHECK(mixed.bits[8].state==BitState::known_difference&&mixed.bits[8].raw_known_difference);
    CHECK(mixed.bits[7].state==BitState::masked&&mixed.bits[7].raw_unknown);
    CHECK(mixed.bits[6].state==BitState::unknown&&!mixed.bits[6].raw_known_difference);
    CHECK(mixed.bits[6].expected=='z'&&mixed.bits[6].actual=='x');
    CHECK(mixed.bits[2].state==BitState::masked&&mixed.bits[2].raw_known_difference);
    CHECK(mixed.bits[0].state==BitState::masked&&mixed.bits[0].raw_unknown);
    CHECK(format(mixed,Operand::expected,Format::binary).text=="0b1xz0010xz");
    CHECK(format(mixed,Operand::expected,Format::hex).text=="0x1[xz00][10xz]");
    CHECK(format(mixed,Operand::actual,Format::hex).text=="0x0[zx10][11x0]");
    CHECK(format(mixed,Operand::expected,Format::hex).left_padding==3);
    CHECK(format(mixed,Operand::expected,Format::signed_decimal).state==FormatState::unknown_value);
    CHECK(format(mixed,Operand::actual,Format::signed_q,4).state==FormatState::unknown_value);
    CHECK(format(mixed,Operand::actual,Format::signed_q,4).text.empty());
    CHECK(format(mixed,Operand::mask,Format::binary).text=="0b101101010");
    CHECK(format(mixed,Operand::mask,Format::signed_decimal).state==FormatState::invalid);

    const auto partial=analyze(event(3,"xxx","zzz","111","UNKNOWN"));
    CHECK(format(partial,Operand::expected,Format::hex).text=="0x[0xxx]");
    CHECK(format(partial,Operand::actual,Format::hex).text=="0x[0zzz]");
    CHECK(partial.bits.size()==3&&format(partial,Operand::expected,Format::hex).left_padding==1);
    const auto whole=analyze(event(8,"xxxxzzzz","zzzzxxxx","11111111","UNKNOWN"));
    CHECK(format(whole,Operand::expected,Format::hex).text=="0xXZ");
    CHECK(format(whole,Operand::actual,Format::hex).text=="0xZX");
    const auto ignored=analyze(event(4,"x001","z001","0111","MATCH"));
    CHECK(ignored.counts.known_equal==3&&ignored.counts.masked_unknown==1&&ignored.counts.unknown==0);
    CHECK(format(ignored,Operand::actual,Format::signed_decimal).state==FormatState::unknown_value);
    CHECK(format(ignored,Operand::actual,Format::signed_decimal).text.empty());

    const auto q=analyze(event(4,"0011","1101","1111"));
    CHECK(format(q,Operand::expected,Format::signed_q,2).text=="0.75");
    CHECK(format(q,Operand::actual,Format::signed_q,2).text=="-0.75");
    CHECK(format(q,Operand::actual,Format::signed_q,0).text=="-3");
    const auto precise=analyze(event(65,std::string(65,'0'),std::string(64,'0')+"1",std::string(65,'1')));
    CHECK(format(precise,Operand::actual,Format::signed_q,65).text=="0.00000000000000000002710505431213761085018632002174854278564453125");

    const auto missing=analyze(event(9,std::nullopt,"100000001",std::nullopt,"NONE","SAMPLE"));
    CHECK(missing.state==State::ready&&missing.counts.mask_missing==9&&missing.counts.raw_missing==9);
    CHECK(missing.counts.selected==0&&missing.bits[8].state==BitState::mask_missing);
    CHECK(!missing.bits[8].expected&&missing.bits[8].actual=='1'&&!missing.bits[8].mask);
    CHECK(format(missing,Operand::expected,Format::binary).state==FormatState::missing);
    CHECK(format(missing,Operand::actual,Format::signed_decimal).text=="-255");
    CHECK(format(missing,Operand::actual,Format::signed_q,4).text=="-15.9375");
    CHECK(format(missing,Operand::mask,Format::binary).state==FormatState::missing);
    const auto unmaskedEvidence=analyze(event(3,"000","100",std::nullopt,"FAIL","ISSUE"));
    CHECK(unmaskedEvidence.counts.known_difference==0&&unmaskedEvidence.counts.raw_known_difference==1&&unmaskedEvidence.counts.mask_missing==3);
    const auto missingSelected=analyze(event(1,std::nullopt,"x","1","FAIL","ISSUE"));
    CHECK(missingSelected.counts.missing==1&&missingSelected.counts.raw_unknown==1&&missingSelected.counts.raw_missing==1);
    CHECK(missingSelected.bits[0].state==BitState::operand_missing);

    const auto tooWide=analyze(event(1025,std::string(1025,'0'),std::string(1025,'1'),std::string(1025,'1')));
    CHECK(tooWide.state==State::unsupported_width&&tooWide.width==1025&&tooWide.bits.empty());
    CHECK(format(tooWide,Operand::actual,Format::hex).state==FormatState::unsupported);
    svut::events::Event legacy;legacy.kind="ISSUE";legacy.result="SKIP";
    const auto unavailable=analyze(legacy);
    CHECK(unavailable.state==State::missing_width&&!unavailable.width&&unavailable.bits.empty());
    CHECK(format(unavailable,Operand::expected,Format::binary).state==FormatState::missing);
    auto malformed=event(3,"100","000","111");malformed.actual="00"; // protect public entrypoint too
    CHECK(analyze(malformed).state==State::invalid);
    malformed.actual="00q";CHECK(analyze(malformed).state==State::invalid);
    malformed.actual="000";malformed.mask="1x1";CHECK(analyze(malformed).state==State::invalid);
    malformed.mask="000";CHECK(analyze(malformed).state==State::invalid);
    malformed.width=0;CHECK(analyze(malformed).state==State::invalid);
    malformed.width.reset();CHECK(analyze(malformed).state==State::invalid);

    // A genuine prior accepted S13 backend log, parsed/indexed by the E03
    // product itself. Do not reconstruct its values from an image or V1 text.
    auto real=d03_fixture::real_event(argv[1]);
    const auto observed=analyze(real);
    CHECK(observed.width==8&&observed.source.run==real.run&&observed.source.task==real.task);
    CHECK(observed.source.seq==17&&observed.source.epoch==1&&observed.source.tick==16);
    CHECK(observed.source.channel=="default"&&observed.source.field=="rsp_data");
    CHECK(format(observed,Operand::expected,Format::hex).text=="0x55");
    CHECK(format(observed,Operand::actual,Format::signed_decimal).text=="85");
    CHECK(observed.counts.known_equal==8);
    std::cout<<"D03 width/format/mask/bit-position and genuine V2 receipt evidence PASS\n";
    return 0;
}
