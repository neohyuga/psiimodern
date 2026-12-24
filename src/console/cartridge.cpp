// SPDX-License-Identifier: GPL-3.0-or-later
#include "console/cartridge.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#endif
#include <algorithm>
#include <bit>
#include <cstring>
#include <fstream>
#include <stdexcept>
#if defined(__SHA__) && defined(__SSSE3__) && defined(__SSE4_1__)
#include <immintrin.h>
#endif

namespace psii {
namespace {
constexpr std::array<std::uint32_t, 64> K{
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

std::string to_hex(const unsigned char* hash, unsigned length) {
    constexpr char hex[]="0123456789abcdef";
    std::string id;
    id.resize(length*2);
    for(unsigned i=0;i<length;i++) {
        id[2*i]=hex[hash[i]>>4];
        id[2*i+1]=hex[hash[i]&15];
    }
    return id;
}

std::string sha1_digest(std::span<const std::uint8_t> bytes) {
#ifndef _WIN32
    // FIPS 180-4. Only used to tell cartridges apart.
    std::array<std::uint32_t,5> h{0x67452301u,0xefcdab89u,0x98badcfeu,0x10325476u,0xc3d2e1f0u};
    Bytes data(bytes.begin(),bytes.end());
    data.push_back(0x80);
    while(data.size()%64!=56) data.push_back(0);
    const auto bits=std::uint64_t(bytes.size())*8;
    for(int shift=56;shift>=0;shift-=8) data.push_back(std::uint8_t(bits>>shift));
    for(std::size_t at=0;at<data.size();at+=64) {
        std::array<std::uint32_t,80> w{};
        for(unsigned i=0;i<16;++i) for(unsigned k=0;k<4;++k) w[i]=(w[i]<<8)|data[at+4*i+k];
        for(unsigned i=16;i<80;++i) w[i]=std::rotl(w[i-3]^w[i-8]^w[i-14]^w[i-16],1);
        auto [a,b,c,d,e]=h;
        for(unsigned i=0;i<80;++i) {
            const auto f=i<20?((b&c)|(~b&d)):i<40?(b^c^d):i<60?((b&c)|(b&d)|(c&d)):(b^c^d);
            const auto k=i<20?0x5a827999u:i<40?0x6ed9eba1u:i<60?0x8f1bbcdcu:0xca62c1d6u;
            const auto next=std::rotl(a,5)+f+e+k+w[i];
            e=d;d=c;c=std::rotl(b,30);b=a;a=next;
        }
        h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;
    }
    unsigned char hash[20]{};
    for(unsigned i=0;i<20;++i) hash[i]=static_cast<unsigned char>(h[i/4]>>(24-8*(i%4)));
    return to_hex(hash,20);
#else
    static const BCRYPT_ALG_HANDLE provider=[] {
        BCRYPT_ALG_HANDLE h{};
        if(BCryptOpenAlgorithmProvider(&h,BCRYPT_SHA1_ALGORITHM,nullptr,0))
            throw std::runtime_error("Hash provider unavailable");
        return h;
    }();
    unsigned char hash[20]{};
    if(BCryptHash(provider,nullptr,0,const_cast<PUCHAR>(bytes.data()),
                  static_cast<ULONG>(bytes.size()),hash,20))
        throw std::runtime_error("Hash computation failed");
    return to_hex(hash,20);
#endif
}
}

Sha256::Sha256()
    : state{0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
            0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u} {}

void Sha256::compress(const std::uint8_t* blocks, std::size_t count) {
#if defined(__SHA__) && defined(__SSSE3__) && defined(__SSE4_1__)
    // Standard Intel/AMD SHA-NI FIPS 180-4 SHA-256 block compression.
    const __m128i shuf=_mm_set_epi64x(0x0c0d0e0f08090a0bLL,0x0405060700010203LL);
    __m128i tmp=_mm_loadu_si128(reinterpret_cast<const __m128i*>(state.data()));
    __m128i state1=_mm_loadu_si128(reinterpret_cast<const __m128i*>(state.data()+4));
    tmp=_mm_shuffle_epi32(tmp,0xB1);       // CDAB
    state1=_mm_shuffle_epi32(state1,0x1B); // EFGH
    __m128i state0=_mm_alignr_epi8(tmp,state1,8); // ABEF
    state1=_mm_blend_epi16(state1,tmp,0xF0);      // CDGH

    for(std::size_t b=0;b<count;++b,blocks+=64) {
        const __m128i abef_save=state0;
        const __m128i cdgh_save=state1;
        __m128i msg0=_mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(blocks+0)),shuf);
        __m128i msg1=_mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(blocks+16)),shuf);
        __m128i msg2=_mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(blocks+32)),shuf);
        __m128i msg3=_mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(blocks+48)),shuf);

        auto round4=[&](const __m128i& m, unsigned idx) {
            __m128i msg=_mm_add_epi32(m,_mm_loadu_si128(reinterpret_cast<const __m128i*>(K.data()+idx)));
            state1=_mm_sha256rnds2_epu32(state1,state0,msg);
            msg=_mm_shuffle_epi32(msg,0x0E);
            state0=_mm_sha256rnds2_epu32(state0,state1,msg);
        };
        auto sched=[](__m128i& m0, const __m128i& m1, const __m128i& m2, const __m128i& m3) {
            m0=_mm_sha256msg1_epu32(m0,m1);
            __m128i t=_mm_alignr_epi8(m3,m2,4);
            m0=_mm_add_epi32(m0,t);
            m0=_mm_sha256msg2_epu32(m0,m3);
        };

        round4(msg0,0);  sched(msg0,msg1,msg2,msg3);
        round4(msg1,4);  sched(msg1,msg2,msg3,msg0);
        round4(msg2,8);  sched(msg2,msg3,msg0,msg1);
        round4(msg3,12); sched(msg3,msg0,msg1,msg2);

        round4(msg0,16); sched(msg0,msg1,msg2,msg3);
        round4(msg1,20); sched(msg1,msg2,msg3,msg0);
        round4(msg2,24); sched(msg2,msg3,msg0,msg1);
        round4(msg3,28); sched(msg3,msg0,msg1,msg2);

        round4(msg0,32); sched(msg0,msg1,msg2,msg3);
        round4(msg1,36); sched(msg1,msg2,msg3,msg0);
        round4(msg2,40); sched(msg2,msg3,msg0,msg1);
        round4(msg3,44); sched(msg3,msg0,msg1,msg2);

        round4(msg0,48);
        round4(msg1,52);
        round4(msg2,56);
        round4(msg3,60);

        state0=_mm_add_epi32(state0,abef_save);
        state1=_mm_add_epi32(state1,cdgh_save);
    }

    tmp=_mm_shuffle_epi32(state0,0x1B);    // FEBA
    state1=_mm_shuffle_epi32(state1,0xB1); // DCHG
    state0=_mm_blend_epi16(tmp,state1,0xF0); // DCBA
    state1=_mm_alignr_epi8(state1,tmp,8);    // HGFE
    _mm_storeu_si128(reinterpret_cast<__m128i*>(state.data()),state0);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(state.data()+4),state1);
#else
    for(std::size_t b=0;b<count;++b,blocks+=64) {
        std::uint32_t w[64];
        for(unsigned i=0;i<16;++i) {
            std::uint32_t v;
            std::memcpy(&v,blocks+4*i,4);
            w[i]=__builtin_bswap32(v);
        }
        for(unsigned i=16;i<64;++i) {
            const auto s0=std::rotr(w[i-15],7)^std::rotr(w[i-15],18)^(w[i-15]>>3);
            const auto s1=std::rotr(w[i-2],17)^std::rotr(w[i-2],19)^(w[i-2]>>10);
            w[i]=w[i-16]+s0+w[i-7]+s1;
        }
        auto a=state[0],b0=state[1],c=state[2],d=state[3];
        auto e=state[4],f=state[5],g=state[6],h=state[7];
        for(unsigned i=0;i<64;++i) {
            const auto S1=std::rotr(e,6)^std::rotr(e,11)^std::rotr(e,25);
            const auto ch=(e&f)^(~e&g);
            const auto t1=h+S1+ch+K[i]+w[i];
            const auto S0=std::rotr(a,2)^std::rotr(a,13)^std::rotr(a,22);
            const auto maj=(a&b0)^(a&c)^(b0&c);
            const auto t2=S0+maj;
            h=g; g=f; f=e; e=d+t1;
            d=c; c=b0; b0=a; a=t1+t2;
        }
        state[0]+=a; state[1]+=b0; state[2]+=c; state[3]+=d;
        state[4]+=e; state[5]+=f; state[6]+=g; state[7]+=h;
    }
#endif
}

void Sha256::update(const void* data, std::size_t size) {
    if(!size) return;
    const auto* p=static_cast<const std::uint8_t*>(data);
    total+=size;
    if(filled) {
        const auto take=std::min(size,64-filled);
        std::memcpy(buf.data()+filled,p,take);
        filled+=take; p+=take; size-=take;
        if(filled==64) {
            compress(buf.data(),1);
            filled=0;
        }
    }
    if(size>=64) {
        const auto n=size/64;
        compress(p,n);
        p+=n*64; size-=n*64;
    }
    if(size) {
        std::memcpy(buf.data(),p,size);
        filled=size;
    }
}

std::string Sha256::finish() {
    const std::uint64_t bits=total*8;
    buf[filled++]=0x80;
    if(filled>56) {
        std::memset(buf.data()+filled,0,64-filled);
        compress(buf.data(),1);
        filled=0;
    }
    std::memset(buf.data()+filled,0,56-filled);
    const std::uint64_t be_bits=__builtin_bswap64(bits);
    std::memcpy(buf.data()+56,&be_bits,8);
    compress(buf.data(),1);
    unsigned char out[32];
    for(unsigned i=0;i<8;++i) {
        const std::uint32_t v=__builtin_bswap32(state[i]);
        std::memcpy(out+4*i,&v,4);
    }
    return to_hex(out,32);
}

std::string sha256(std::span<const std::uint8_t> bytes) {
    Sha256 h;
    h.update(bytes.data(),bytes.size());
    return h.finish();
}

Bytes Cartridge::read_file(const std::filesystem::path& path) {
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    if(!input) throw std::runtime_error("Cannot open cartridge");
    auto size=input.tellg();
    if(size!=786432 && size!=1048576)
        throw std::runtime_error("Unknown cartridge size. Use an uncompressed, headerless US/Europe dump.");
    Bytes bytes(static_cast<std::size_t>(size));
    if(!input.seekg(0).read(reinterpret_cast<char*>(bytes.data()),size) || input.peek()!=EOF)
        throw std::runtime_error("Incomplete or changing cartridge");
    return bytes;
}

static bool brazilian(std::string_view id) {
    return id=="ab62fac112cb4dd1f19cb973bd7952b161f6d100" ||
           id=="062685b7c023effe8ba43513ad5834be06fb5c9e";
}

Bytes Cartridge::brazilian_data(const std::filesystem::path& path) {
    auto data=read_file(path);
    if(!brazilian(sha1_digest(data))) throw std::runtime_error("Expected the original Tec Toy cartridge");
    return data;
}

Cartridge Cartridge::load(const std::filesystem::path& path) {
    auto bytes=read_file(path);
    const auto id=sha1_digest(bytes);
    if(bytes.size()==786432 && (id==rev_a || id==first_us)) return Cartridge(std::move(bytes),id);
    if(id=="fc186c681e110723b4be5590f242c73d5004c8a7")
        throw std::runtime_error("Japanese cartridge. Use either US/Europe release.");
    if(brazilian(id))
        throw std::runtime_error("Brazilian Tec Toy cartridge. Use either US/Europe release.");
    throw std::runtime_error("Unknown cartridge SHA-1 "+id+". Use an unmodified US/Europe dump.");
}

Image blank_save() {
    Image image;
    image.fill(255);
    return image;
}
bool valid_slot(const Image& image,unsigned slot) {
    if(slot>=8) return false;
    const auto* p=image.data()+slot*1024;
    unsigned sum=0;
    for(unsigned i=0;i<0x39e;i++) sum+=p[i];
    return (sum&65535)==unsigned(p[0x39e]*256+p[0x39f]);
}
bool consistent(const Image& image) {
    if(!std::equal(image.begin(),image.begin()+4096,image.begin()+4096)) return false;
    for(unsigned slot=0;slot<4;slot++) if(!valid_slot(image,slot)) return false;
    return true;
}
bool repairable(const Image& image) {
    for(unsigned slot=0;slot<4;slot++) {
        const bool primary=valid_slot(image,slot), mirror=valid_slot(image,slot+4);
        if(!primary && !mirror) return false;
        const auto first=image.begin()+1024*slot;
        // The scan at $D22A skips the checksums when both occupied
        // marks are clear. Do not rely on it to repair an empty pair.
        if(primary!=mirror && !first[0x39c] && !first[4096+0x39c]) return false;
        // Two passing copies are left alone. Even the unchecked tail
        // must agree for a later save.
        if(primary && mirror && !std::equal(first,first+1024,first+4096)) return false;
    }
    return true;
}

} // namespace psii
