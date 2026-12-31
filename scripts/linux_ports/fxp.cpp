#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_dsp/juce_dsp.h>
#include "FxpVitalConverter.h"
#include <iostream>
#include <fstream>
#include <stdexcept>
using Json=nlohmann::json;
void check(bool pass) { if (!pass) throw std::runtime_error("unexpected FXP result"); }
int main(int argc,char** argv){
    check(argc == 2);
    std::ifstream cases("cases.txt");
    char type; int len,channels;
    int num=0;
    while(cases>>type>>len>>channels){
        Json state;
        auto f=juce::File::getCurrentWorkingDirectory().getChildFile("fixture-"+std::to_string(channels)+"-"+std::to_string(len)+".wav");
        if(type=='w'){
            bool ok=fxp2vital::wavetableToJson(f,"QA",state);
            int frames=std::min(len/2048,256);
            check(ok==(frames>0));
            if(ok){
                auto& list=state.at("groups").at(0).at("components").at(0).at("keyframes");
                check(list.size()==(size_t)frames);
                for(int i=0;i<frames;++i){
                    check(list.at(i).at("position")== (frames==1?0:(int)std::round(i*255.0/(frames-1))));
                    check(list.at(i).at("wave_data").get<std::string>().size()==10924);
                }
            }
            std::cout<<"frames "<<len<<" "<<frames<<"\n";
        }else{
            bool ok=fxp2vital::sampleToJson(f,"QA",state);
            int samples=std::min(len,4194304);
            check(ok==(samples>0));
            if(ok){
                check(state.at("length")==samples && state.at("sample_rate")==48000);
                check(state.count("samples_stereo")==size_t(channels==2));
                for(int c=0;c<channels;c++){
                    auto text=state.at(c?"samples_stereo":"samples").get<std::string>();
                    juce::MemoryOutputStream decoded;
                    check(juce::Base64::convertFromBase64(decoded,juce::String(text)));
                    check(decoded.getDataSize()==(size_t)samples*2);
                    std::ofstream out(std::string(argv[1])+"-"+std::to_string(num)+"-"+std::to_string(c)+".pcm",std::ios::binary);
                    out.write((const char*)decoded.getData(),decoded.getDataSize());
                }
            }
            std::cout<<"samples "<<len<<" "<<samples<<" "<<channels<<"\n";
        }
        std::ofstream result(std::string(argv[1])+"-"+std::to_string(num++)+".json",std::ios::binary);
        result<<state.dump();
    }
    check(num == 24);
}
