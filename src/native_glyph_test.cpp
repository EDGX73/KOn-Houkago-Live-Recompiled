#include "native_glyphs.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
// Button glyph labels per style and, given textures dumped with
// KON_TEXTURE_DUMP (native_glyph_test <out-folder> <dump.bmp>...), the hash
// check and the redrawn texture for every style, for visual review.
using namespace kon;
void check(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
bool is(std::uint8_t style,glyph_table::Face face,std::string_view text){return glyph_detail::label(style,face)==text;}
std::vector<std::uint32_t> read_dump(const std::filesystem::path& path,unsigned& width,unsigned& height){
    std::ifstream in(path,std::ios::binary);std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)),{});
    check(bytes.size()>=54 && bytes[0]=='B' && bytes[1]=='M',"Not a texture dump");
    const auto u32=[&](std::size_t o){return std::uint32_t(bytes[o])|(std::uint32_t(bytes[o+1])<<8)|(std::uint32_t(bytes[o+2])<<16)|(std::uint32_t(bytes[o+3])<<24);};
    width=u32(18);height=std::uint32_t(-std::int32_t(u32(22)));
    std::vector<std::uint32_t> pixels(std::size_t(width)*height);
    check(bytes.size()>=54+pixels.size()*4,"Truncated texture dump");
    for(std::size_t i=0;i<pixels.size();++i){const auto* p=&bytes[54+i*4];pixels[i]=std::uint32_t(p[2])|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[0])<<16)|(std::uint32_t(p[3])<<24);}
    return pixels;
}
// Independent bounds measured on the decoded atlas. The star touches
// Circle at x=400, and the last four flags overhang adjacent heads.
int note_face(int x,int y){
    if(y>=5 && y<56){
        if(x>=6 && x<160 && (x-6)%40<35)return (x-6)/40;
        if(x>=208 && x<361 && (x-208)%40<33)return (x-208)/40;
    }
    if((y>=6 && y<56) || (y>=62 && y<112)){
        const int base=y<56?401:1;
        if(x>=base && x<base+82){
            const int dx=x-base;
            if(y%56<30)return dx<43?int(y>=56)*2:int(y>=56)*2+1;
            if(dx<80)return int(y>=56)*2+dx/40;
        }
    }
    for(int row=0;row<6;++row){
        const int top=(row<3?174:233)+20*(row%3),left=row<3?2:5;
        if(y>=top && y<top+16 && x>=left && x<left+56)return (x-left)/14;
    }
    return -1;
}
void check_notes(const std::vector<std::uint32_t>& original){
    auto styled=original;
    check(apply_button_glyphs(styled,512,512,0x6e1630b1206b6500ull,1),"Xbox atlas");
    for(int y=0;y<512;++y)for(int x=0;x<512;++x){
        const int i=y*512+x,f=note_face(x,y);
        const auto p=styled[i];
        check((p>>24)==(original[i]>>24),"Alpha changed");
        if(f<0){check(p==original[i],"Arrow, star or neighbor changed");continue;}
        if(!(p>>24))continue;
        // Compare chroma independently of highlight/shadow intensity.
        // One channel level of error is allowed for rounding.
        constexpr int rgb[][3]={{92,200,60},{232,58,58},{245,208,32},{46,122,240}};
        const int channels[]{int(p&255),int((p>>8)&255),int((p>>16)&255)};
        const auto [low,high]=std::minmax_element(channels,channels+3);
        const auto [lo,hi]=std::minmax_element(rgb[f],rgb[f]+3);
        for(int k=0;k<3;++k)
            check(std::abs((channels[k]-*low)*(*hi-*lo)-(rgb[f][k]-*lo)*(*high-*low))<=*hi-*lo,
                  "Old or adjacent hue in note or hold");
    }
}
void check_menu(std::uint64_t hash,unsigned w,unsigned h,const std::vector<std::uint32_t>& original,
                const std::vector<std::uint32_t>& styled,std::uint8_t style){
    using namespace glyph_detail;
    std::vector<std::uint32_t> mask(w*h);
    Canvas ink{mask,w,h};
    for(const auto& g:glyph_table::glyphs){
        if(g.hash!=hash || g.kind==glyph_table::Kind::Pill || g.kind==glyph_table::Kind::Note)continue;
        const bool ring=g.kind==glyph_table::Kind::Ring;
        const float cx=ring?g.x+.5f:Canvas::badge_x(g),cy=ring?g.y+.5f:g.y,r=g.radius;
        if(!ring)ink.button(cx,cy,r*.96f,label(style,g.face),0xffffffffu);
        for(int y=int(cy-r-2);y<cy+r+2;++y)for(int x=int(cx-r-2);x<cx+r+2;++x){
            if(!ink.at(x,y))continue;
            const auto i=y*w+x,p=styled[i];
            const float d=std::hypot(x+.5f-cx,y+.5f-cy);
            if(!ring){
                check((p>>24)==(original[i]>>24),"Badge alpha");
                if(d<r*.89f && !mask[i])check(luma(p)<60,"Residual PSP symbol");
            }else{
                if(d<r*.81f)check((p>>24)==255,"Transparent hole in ring");
                else check((p>>24)==(original[i]>>24),"Ring outline alpha");
                if(style==1 && d<r+1.6f && (p>>24))
                    check(channel(p,0)<=channel(p,1)+18,"Residual red band");
            }
        }
    }
}
void regression(){
    // Exercise the erased symbol and the transparent hole in CTest even
    // when the private game textures aren't available.
    for(const auto& g:glyph_table::glyphs){
        const bool ring=g.kind==glyph_table::Kind::Ring;
        if(!ring && g.kind!=glyph_table::Kind::Badge)continue;
        const float cx=ring?g.x+.5f:glyph_detail::Canvas::badge_x(g),cy=ring?g.y+.5f:g.y;
        std::vector<std::uint32_t> source(g.width*g.height);
        glyph_detail::Canvas mock{source,g.width,g.height};
        for(int y=int(cy-g.radius);y<cy+g.radius;++y)for(int x=int(cx-g.radius);x<cx+g.radius;++x){
            const float d=std::hypot(x+.5f-cx,y+.5f-cy)/g.radius;
            if(auto* p=mock.at(x,y);p && d>.55f && d<(ring?1.f:.87f))
                *p=ring?0xff3300ffu:0xffffffffu;
        }
        auto styled=source;
        apply_button_glyphs(styled,g.width,g.height,g.hash,1);
        check_menu(g.hash,g.width,g.height,source,styled,1);
    }
    std::vector<std::uint32_t> atlas(512*512,0);
    // Sample all six strips, including the first untouched star and arrows.
    for(int y:{180,202,221,240,260,280})for(int x=8;x<130;x+=14)
        atlas[y*512+x]=0x801060EEu;
    for(auto [x,y]:{std::pair{442,19},{481,19},{42,74},{81,74},{400,41},{404,42},
                    {84,95},{140,96},{175,46},{367,46},{10,44},{212,37}})
        atlas[y*512+x]=0x801060EEu;
    check_notes(atlas);
    auto ps=atlas;
    check(!apply_button_glyphs(ps,512,512,0x6e1630b1206b6500ull,2) && ps==atlas,"Original PlayStation pixels");
    for(float center:{15.f,15.5f})for(float radius:{4.6f,10.f})for(auto word:{"A","B","X","Y","LB","SHIFT","12"}){
        std::vector<std::uint32_t> pixels(32*32,0xff000000u);
        glyph_detail::Canvas{pixels,32,32}.button(center,center,radius,word,0xffffffffu);
        int left=32,right=-1,top=32,bottom=-1;
        for(int y=0;y<32;++y)for(int x=0;x<32;++x)if((pixels[y*32+x]&255)>16){
            left=std::min(left,x);right=std::max(right,x);
            top=std::min(top,y);bottom=std::max(bottom,y);
            check(std::hypot(x+.5f-center,y+.5f-center)<=radius+.5f,"Ink outside disc");
        }
        check(right>=left && std::abs((left+right+1)*.5f-center)<=.5f &&
              std::abs((top+bottom+1)*.5f-center)<=.5f,"Off-center label");
    }
}
int main(int argc,char** argv){try{
    regression();
    using glyph_table::Face;
    check(is(1,Face::Cross,"B") && is(1,Face::Circle,"A") && is(1,Face::Square,"X") && is(1,Face::Triangle,"Y"),"Xbox labels (A confirms as Circle)");
    check(is(3,Face::Cross,"B") && is(3,Face::Circle,"A") && is(3,Face::Square,"Y") && is(3,Face::Triangle,"X"),"Nintendo labels");
    check(is(0,Face::Cross,"Z") && is(0,Face::Circle,"X") && is(0,Face::Square,"A") && is(0,Face::Triangle,"S"),"Keyboard labels (default keys)");
    check(glyph_detail::label(2,Face::Cross).empty() && glyph_detail::label(2,Face::Start).empty(),"PlayStation keeps the original glyphs");
    check(is(0,Face::Start,"ENTER") && is(0,Face::Select,"BKSP") && is(1,Face::Start,"MENU") && is(1,Face::Select,"VIEW") && is(3,Face::Start,"+") && is(3,Face::Select,"-"),"START/SELECT labels");
    for(const auto& g:glyph_table::glyphs)for(std::uint8_t style=0;style<5;++style){for(const char c:glyph_detail::label(style,g.face))check(glyph_detail::letter(c)!=nullptr,"Every label has letters");}
    unsigned redrawn=0;
    for(int i=2;i<argc;++i){
        unsigned w=0,h=0;auto pixels=read_dump(argv[i],w,h);
        const auto hash=texture_hash(pixels,w,h);const auto name=std::filesystem::path(argv[i]).stem().string();
        char expected[17];std::snprintf(expected,sizeof expected,"%016llx",static_cast<unsigned long long>(hash));
        check(name.rfind(expected,0)==0,"Dump hash differs from texture_hash");
        if(!has_button_glyphs(hash,w,h))continue;
        if(hash==0x6e1630b1206b6500ull)check_notes(pixels);
        static const char* names[]{"keyboard","xbox","playstation","nintendo","generic"};
        for(std::uint8_t style=0;style<5;++style){
            auto copy=pixels;const bool changed=apply_button_glyphs(copy,w,h,hash,style);
            check(changed==(style!=2),"Styles other than PlayStation redraw");
            if(style==2)check(copy==pixels,"PlayStation pixels changed");
            if(style!=2)check_menu(hash,w,h,pixels,copy,style);
            const auto out=std::filesystem::path(argv[1])/(name+"_"+names[style]);
            dump_decoded_texture_to(copy,w,h,out.string()+".bmp");++redrawn;
        }
    }
    std::cout<<"PASS: button and START/SELECT labels for keyboard, Xbox, Nintendo and generic pads; "<<redrawn<<" styled textures written\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
