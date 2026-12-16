#pragma once
#include <opencv2/imgproc.hpp>
#include <fstream>
#include <map>
#include <codecvt>
#include <locale>

// Offline coverage masks for the fixed set of UI characters.
class CjkText {
    struct Glyph { unsigned char advance; cv::Mat alpha; };
    std::map<char32_t,Glyph> glyphs;
public:
    bool init(){
        std::ifstream in("ui.bin",std::ios::binary);
        char32_t code;
        while(in.read(reinterpret_cast<char*>(&code),4)){
            Glyph &g=glyphs[code];
            g.advance=in.get();
            g.alpha.create(48,48,CV_8U);
            if(!in.read(reinterpret_cast<char*>(g.alpha.data),48*48)) return false;
        }
        return glyphs.size()>=95;
    }
    void put(cv::Mat &img,const std::string &text,cv::Point pos,int px,const cv::Scalar &color){
        std::wstring_convert<std::codecvt_utf8<char32_t>,char32_t> utf;
        int size=cvRound(px*48./38);
        cv::Mat mask;
        for(auto ch:utf.from_bytes(text)){
            auto it=glyphs.find(ch);
            if(it==glyphs.end()) continue;
            const Glyph &g=it->second;
            cv::resize(g.alpha,mask,{size,size},0,0,cv::INTER_AREA);
            for(int y=0;y<size && pos.y+y<img.rows;y++){
                if(pos.y+y<0)continue;
                auto row=img.ptr<cv::Vec3b>(pos.y+y);
                for(int x=0;x<size && pos.x+x<img.cols;x++){
                    int a=mask.at<unsigned char>(y,x);
                    if(!a || pos.x+x<0)continue;
                    auto &p=row[pos.x+x];
                    for(int c=0;c<3;c++) p[c]=(p[c]*(255-a)+color[c]*a+127)/255;
                }
            }
            pos.x+=cvRound(px*g.advance/38.);
        }
    }
};
