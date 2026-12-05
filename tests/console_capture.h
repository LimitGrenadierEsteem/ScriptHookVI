#pragma once
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <vector>
#include <cstdint>

// The console and its children paint their real native surfaces into this DIB.
inline bool console_capture(HWND window, HWND canvas, HWND input, int w, int h,
                            const std::filesystem::path& path = {}, std::uint64_t* fingerprint = nullptr) {
    if (!SetWindowPos(window,nullptr,0,0,w,h,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE)) return false;
    HDC dc=CreateCompatibleDC(nullptr);
    if (!dc) return false;
    BITMAPINFO info{};
    auto& b=info.bmiHeader;
    b.biSize=sizeof(b);b.biWidth=w;b.biHeight=-h;b.biPlanes=1;b.biBitCount=32;
    b.biCompression=BI_RGB;b.biSizeImage=w*h*4;
    void* bits=nullptr;
    HBITMAP image=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    if(!image||!bits){if(image)DeleteObject(image);DeleteDC(dc);return false;}
    HGDIOBJ old=SelectObject(dc,image);
    bool ok=old && old!=HGDI_ERROR;
    if(ok){
        PatBlt(dc,0,0,w,h,BLACKNESS);
        SendMessageW(window,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);
        for(HWND child:{canvas}){
            RECT r{}; if(!GetWindowRect(child,&r)){ok=false;break;}
            POINT pt{r.left,r.top};if(!ScreenToClient(window,&pt)){ok=false;break;}
            int save=SaveDC(dc);if(!save){ok=false;break;}
            SetViewportOrgEx(dc,pt.x,pt.y,nullptr);
            IntersectClipRect(dc,0,0,r.right-r.left,r.bottom-r.top);
            SendMessageW(child,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);
            RestoreDC(dc,save);
        }
        GdiFlush();
        ok=ok && GetPixel(dc,w/2,0)==RGB(52,59,69) && GetPixel(dc,w/2,1)==RGB(52,59,69) &&
           GetPixel(dc,18,14)==RGB(66,78,92) &&
           GetPixel(dc,w/2,77)==RGB(40,45,54);
        HWND transcript=nullptr,child=nullptr;
        while((child=FindWindowExW(window,child,L"EDIT",nullptr))!=nullptr)
            if(GetWindowLongPtrW(child,GWL_STYLE)&ES_READONLY){transcript=child;break;}
        if(transcript && SendMessageW(transcript,WM_GETTEXTLENGTH,0,0)>0)
            ok=ok && GetPixel(dc,w/2,99)==RGB(33,38,46);
        if(fingerprint) {
            std::uint64_t hash=14695981039346656037ull;
            const auto* pixels=static_cast<const std::uint32_t*>(bits);
            for(int y=78;y<h-64;++y)for(int x=1;x<w-1;++x){
                hash^=pixels[y*w+x]&0xffffffu;
                hash*=1099511628211ull;
            }
            *fingerprint=hash;
        }
        if(ok && !path.empty()){
            BITMAPFILEHEADER f{};f.bfType=0x4d42;
            f.bfOffBits=sizeof(f)+sizeof(b);f.bfSize=f.bfOffBits+b.biSizeImage;
            std::ofstream out(path,std::ios::binary);
            out.write(reinterpret_cast<const char*>(&f),sizeof(f));
            out.write(reinterpret_cast<const char*>(&b),sizeof(b));
            out.write(static_cast<const char*>(bits),b.biSizeImage);
            ok=static_cast<bool>(out);
        }
        SelectObject(dc,old);
    }
    DeleteObject(image);DeleteDC(dc);
    return ok;
}
