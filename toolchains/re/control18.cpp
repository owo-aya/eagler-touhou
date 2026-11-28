#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include "../../ports/th18/src/dev/compare_fields.h"

// Interactive TH18 developer control. It uses the game's existing logical
// frame handshake; no desktop keyboard injection or state/trajectory files.
int wmain(int argc,wchar_t** argv) {
    if(argc<4) {
        std::puts("control18 EXE GAME_DIR USER_DIR [--compare-seed N]\nCommands: p, n FRAMES, u HEX_ACTIONS, pad HEX_XINPUT_BUTTONS, axis X Y, image PATH.bmp, sound, q");
        return 1;
    }
    wchar_t name[128];const DWORD pid=GetCurrentProcessId();
    swprintf_s(name,L"Local\\TH18Compare-%lu-Ready",pid);
    HANDLE ready=CreateEventW(nullptr,FALSE,FALSE,name);
    swprintf_s(name,L"Local\\TH18Compare-%lu-Resume",pid);
    HANDLE resume=CreateEventW(nullptr,FALSE,FALSE,name);
    swprintf_s(name,L"Local\\TH18Compare-%lu-State",pid);
    HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(CompareChannel),name);
    auto* channel=static_cast<CompareChannel*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(CompareChannel)));
    std::memset(channel,0,sizeof(*channel));
    const auto executable=std::filesystem::absolute(argv[1]).wstring();
    const auto game=std::filesystem::absolute(argv[2]).wstring();
    const auto user=std::filesystem::absolute(argv[3]).wstring();
    std::filesystem::create_directories(user);
    std::wstring command=L"\""+executable+L"\" --game-dir \""+game+L"\" --user-dir \""+user+
        L"\" --compare-ipc "+std::to_wstring(pid);
    STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION process{};
    if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,game.c_str(),&startup,&process)) {
        std::printf("CreateProcess error=%lu\n",GetLastError());return 1;
    }
    auto wait=[&] {
        HANDLE objects[]={ready,process.hProcess};
        if(WaitForMultipleObjects(2,objects,FALSE,INFINITE)==WAIT_OBJECT_0)return true;
        DWORD code;GetExitCodeProcess(process.hProcess,&code);std::printf("EXIT code=%08lx\n",code);return false;
    };
    auto show=[&] {
        const auto& s=channel->current;const auto* f=s.fields;
        float x,y;std::memcpy(&x,&f[FieldPlayerX],4);std::memcpy(&y,&f[FieldPlayerY],4);
        std::printf("tick=%u phase=%s app=%u/%u menu=%u/%u stage=%u replay=%u input=%08x/%08x player=%u %.3f,%.3f lives=%u\n",
            s.tick,kComparePhaseNames[s.phase],f[FieldState],f[FieldNextState],f[FieldMenuState],f[FieldMenuSubstate],
            f[FieldStage],f[FieldReplayFrame],f[FieldInputHeld],f[FieldInputPressed],f[FieldPlayerPresent],x,y,f[FieldLives]);
        std::fflush(stdout);
    };
    if(!wait())return 1;
    channel->seed = argc == 6 && std::wcscmp(argv[4], L"--compare-seed") == 0
        ? std::wcstoul(argv[5], nullptr, 0) : 0x1234;
    channel->initialize=1;SetEvent(resume);
    if(!wait())return 1;
    channel->initialize=0;show();
    std::string line;
    while(std::getline(std::cin,line)) {
        std::istringstream stream(line);std::string action;stream>>action;
        if(action=="q")break;
        if(action=="u") {channel->gamepad_mode=0;stream>>std::hex>>channel->input;std::printf("input=%08x\n",channel->input);}
        else if(action=="pad") {channel->gamepad_mode=1;stream>>std::hex>>channel->gamepad_buttons;}
        else if(action=="axis") {channel->gamepad_mode=1;stream>>channel->gamepad_x>>channel->gamepad_y;}
        else if(action=="n") {
            uint32_t count=1;stream>>count;const auto end=channel->current.tick+count;
            do {SetEvent(resume);if(!wait())return 1;}
            while(channel->current.tick<end||channel->current.phase!=FrameEnd);
            show();
        } else if(action=="image") {
            std::string path;std::getline(stream>>std::ws,path);
            channel->capture=1;SetEvent(resume);if(!wait())return 1;
            std::printf("capture=%08x size=%ux%u\n",channel->capture_result,channel->image_width,channel->image_height);
            if(SUCCEEDED(HRESULT(channel->capture_result))) {
                const auto size=channel->image_width*channel->image_height*4;
                BITMAPFILEHEADER file{};file.bfType=0x4d42;file.bfOffBits=sizeof(file)+sizeof(BITMAPINFOHEADER);file.bfSize=file.bfOffBits+size;
                BITMAPINFOHEADER info{};info.biSize=sizeof(info);info.biWidth=channel->image_width;
                info.biHeight=-int32_t(channel->image_height);info.biPlanes=1;info.biBitCount=32;info.biSizeImage=size;
                FILE* output=std::fopen(path.c_str(),"wb");
                if(output){std::fwrite(&file,sizeof(file),1,output);std::fwrite(&info,sizeof(info),1,output);
                    std::fwrite(channel->image,size,1,output);std::fclose(output);}
                else std::perror("image");
            }
        } else if(action=="sound") {
            channel->audio_request=1;SetEvent(resume);if(!wait())return 1;
            const auto& state=channel->audio;
            std::printf("audio=%08x mixed=%llu submitted=%llu signal=%llu voices=%u music=%u cursor=%u/%u notifications=%llu writes=%llu peak=%.6f\n",
                channel->audio_result,state.mixed_frames,state.submitted_frames,state.signal_frames,
                state.voices,state.music_playing,state.music_cursor,state.music_bytes,
                state.notifications,state.music_writes,state.peak);
        } else if(action=="p")show();
        std::fflush(stdout);
    }
    channel->quit=1;SetEvent(resume);WaitForSingleObject(process.hProcess,INFINITE);
    DWORD exit_code;GetExitCodeProcess(process.hProcess,&exit_code);
    std::printf("EXIT code=%08lx\n",exit_code);
    CloseHandle(process.hThread);CloseHandle(process.hProcess);UnmapViewOfFile(channel);
    CloseHandle(mapping);CloseHandle(ready);CloseHandle(resume);
    return static_cast<int>(exit_code);
}
