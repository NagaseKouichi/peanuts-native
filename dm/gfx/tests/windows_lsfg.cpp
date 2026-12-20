// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone ARM64 GPU test. Link lsfg_pacer.o, d3d12 and user32.
// Set DM_LSFG_PATH to the private DXIL cache and DM_LSFG_MULT to 4.
#include "../d3d12/lsfg.cpp"
using namespace windows_lsfg;

// Optional arguments are four consecutive 1080p top-down BGRA screenshots.
int main(int argc,char **argv) {
    if (argc!=1 && argc!=5) return 2;
    bool replay=argc==5;
    bool hybrid=option("DM_LSFG_HVX",0)!=0;
    if ((!hybrid && !_wgetenv(L"DM_LSFG_PATH")) || option("DM_LSFG_MULT",0)!=4) return 2;
    ComPtr<ID3D12Device> device;
    require(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)));
    ComPtr<ID3D12CommandQueue> queue;
    D3D12_COMMAND_QUEUE_DESC q{};
    require(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)));
    const UINT width=replay ? 1920 : hybrid ? 1024 : 640;
    const UINT height=replay ? 1080 : hybrid ? 576 : 384, bytes=width*height*4;
    std::vector<UINT> reference, earlier;
    auto load=[&](const char *path,UINT *out) {
        std::ifstream file(path,std::ios::binary);
        BITMAPFILEHEADER header{};
        BITMAPINFOHEADER info{};
        file.read(reinterpret_cast<char*>(&header),sizeof(header));
        file.read(reinterpret_cast<char*>(&info),sizeof(info));
        if (!file || header.bfType!=0x4d42 || info.biBitCount!=32 || info.biWidth!=LONG(width) ||
            info.biHeight!=-LONG(height) || info.biCompression!=BI_RGB) return false;
        if (!file.seekg(header.bfOffBits).read(reinterpret_cast<char*>(out),bytes)) return false;
        for (UINT i=0;i<width*height;++i) {
            UINT p=out[i];
            out[i]=(p&0xff00ff00)|((p>>16)&255)|((p&255)<<16);
        }
        return true;
    };
    auto texture=[](UINT x, UINT y) {
        UINT v=(x/4)*2654435761u+(y/4)*2246822519u;
        return (v^(v>>13))&255u;
    };
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width=width;
    desc.Height=height;
    Chain chain(device.Get(),queue.Get(),desc,nullptr);
    auto buffer = [&](bool upload) {
        ComPtr<ID3D12Resource> r;
        D3D12_HEAP_PROPERTIES props{};
        props.Type = upload ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC d{};
        d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        d.Width=bytes*3;
        d.Height=d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        require(device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&d,
                upload ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST,
                nullptr,IID_PPV_ARGS(&r)));
        return r;
    };
    auto src=buffer(true), dst=buffer(false);
    UINT *pixels=nullptr;
    require(src->Map(0,nullptr,reinterpret_cast<void**>(&pixels)));
    for (UINT k=0;k<3;++k) {
        UINT left=192+16*k;
        for (UINT y=0;y<height;++y) for (UINT x=0;x<width;++x) {
            UINT color = x>=left && x<left+128 && y>=128 && y<256 ? 255 : 0;
            if (hybrid) color=texture(x-16*k,y);
            pixels[(k*height+y)*width+x]=0xff000000u | color*0x10101u;
        }
    }
    if (replay) {
        earlier.resize(width*height);
        reference.resize(width*height);
        if (!load(argv[1],pixels) || !load(argv[2],earlier.data()) || !load(argv[3],reference.data()) ||
            !load(argv[4],pixels+2*width*height)) return 4;
        std::memcpy(pixels+width*height,earlier.data(),bytes);
    }
    src->Unmap(0,nullptr);
    D3D12_TEXTURE_COPY_LOCATION buf{}, img{};
    buf.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    buf.PlacedFootprint.Footprint={DXGI_FORMAT_R8G8B8A8_UNORM,width,height,1,width*4};
    img.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    for (UINT k=0;k<3;++k) {
        chain.count=k;
        chain.begin();
        auto *real=hybrid ? chain.history[k] : chain.frames[k%2];
        real->transition(chain.cmd,D3D12_RESOURCE_STATE_COPY_DEST);
        img.pResource=real->resource.Get();
        buf.pResource=src.Get();
        buf.PlacedFootprint.Offset=bytes*k;
        chain.cmd->CopyTextureRegion(&img,0,0,0,&buf,nullptr);
        if (hybrid) {
            chain.table=k*4;
            chain.run(1,{real},{chain.luma});
            chain.transfer(chain.luma,chain.hvx->reserve(k),false);
            chain.submit();
            chain.hvx->post(k,chain.serial);
            if (k!=2) continue;
            chain.begin();
            ID3D12Resource *field=nullptr;
            for (int i=0;i<1000 && !field;i++) {
                Sleep(1);
                field=chain.hvx->take(k,chain.serial);
            }
            if (!field) return 3;
            chain.transfer(chain.vectors,field,true);
        } else chain.shared();
        if (k==2) for (UINT j=0;j<3;++j) {
            if (hybrid) chain.run(2,{chain.history[1],chain.history[2],chain.vectors},
                                  {chain.generated[j]},(j+1)*.25f);
            else chain.generate(j,(j+1)*.25f);
            auto *out=chain.generated[j];
            out->transition(chain.cmd,D3D12_RESOURCE_STATE_COPY_SOURCE);
            img.pResource=out->resource.Get();
            buf.pResource=dst.Get();
            buf.PlacedFootprint.Offset=bytes*j;
            chain.cmd->CopyTextureRegion(&buf,0,0,0,&img,nullptr);
        }
        chain.submit();
    }
    require(chain.fence->SetEventOnCompletion(chain.serial,nullptr));
    require(dst->Map(0,nullptr,reinterpret_cast<void**>(&pixels)));
    if (replay) {
        double hold=0,interp=0,changed=0;
        for (UINT i=0;i<width*height;++i) {
            for (int shift=0;shift<24;shift+=8) {
                int target=(reference[i]>>shift)&255;
                int delta=std::abs(int((earlier[i]>>shift)&255)-target);
                changed+=delta>4;
                hold+=delta;
                interp+=std::abs(int((pixels[width*height+i]>>shift)&255)-target);
            }
        }
        double size=3.*width*height;
        std::printf("Midpoint MAE %.4f, repeat MAE %.4f, changed channels %.2f%%\n",
                    interp/size,hold/size,100*changed/size);
        dst->Unmap(0,nullptr);
        return 0;
    }
    bool ok=true;
    double prev=271.5;
    for (UINT j=0;j<3;++j) {
        if (hybrid) {
            double error=0;
            for (UINT y=64;y<height-64;y++) for (UINT x=64;x<width-64;x++)
                error+=std::abs(int(pixels[(j*height+y)*width+x]&255)-int(texture(x-16-4*(j+1),y)));
            error/=(width-128)*(height-128);
            std::printf("HVX frame %u mean absolute error %.3f / 255\n",j,error);
            ok &= error<1;
            continue;
        }
        double mass=0, moment=0;
        for (UINT i=0;i<width*height;++i) {
            double v=(pixels[j*width*height+i]&255)/255.;
            mass+=v;
            moment+=v*(i%width);
        }
        double center=moment/std::max(1.,mass), expected=271.5+4*(j+1);
        std::printf("frame %u area %.0f centroid %.2f expected %.2f\n",j,mass,center,expected);
        ok &= mass>15000 && mass<18000 && center>prev && center<287.5 && std::abs(center-expected)<3;
        prev=center;
    }
    dst->Unmap(0,nullptr);
    return ok ? 0 : 1;
}
