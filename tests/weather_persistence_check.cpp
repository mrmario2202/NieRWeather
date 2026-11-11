// Actual scheduler/file format against disposable files, without touching game saves.
#include "../src/plugin/weather.cpp"
#include <vector>
#include <limits>
#include <cstdlib>
namespace nw { Config g_cfg; }
using namespace nw;
static void check(bool ok,const char* message) { if(!ok){fprintf(stderr,"FAIL: %s\n",message);exit(1);} }
static std::vector<unsigned char> bytes(const std::wstring& p) {
    FILE* f=_wfopen(p.c_str(),L"rb"); check(f!=nullptr,"open fixture");
    std::vector<unsigned char> v; int c; while((c=fgetc(f))!=EOF)v.push_back((unsigned char)c); fclose(f); return v;
}
static void write(const std::wstring& p,const void* data,size_t n) {
    FILE* f=_wfopen(p.c_str(),L"wb"); check(f!=nullptr,"write fixture");
    check(fwrite(data,1,n,f)==n,"write bytes"); fclose(f);
}
static GameState world() {
    GameState gs; gs.valid=gs.worldLoaded=gs.cameraValid=gs.playerValid=gs.onlyOpenWorldRooms=true;
    gs.playerPos={100.2f,0.6f,91.5f}; gs.camPos={100,2.2f,91}; return gs;
}
int main() {
    wchar_t temp[MAX_PATH], name[MAX_PATH]; check(GetTempPathW(MAX_PATH,temp)!=0,"temp path");
    check(GetTempFileNameW(temp,L"nwp",0,name)!=0,"unique fixture"); DeleteFileW(name);
    check(CreateDirectoryW(name,nullptr)!=0,"fixture directory");
    std::wstring dir=std::wstring(name)+L"\\", file=dir+L"weather.state", other=dir+L"roundtrip.state", bad=dir+L"bad.state";
    g_cfg=Config{}; g_cfg.chance=1; g_cfg.snowChance=1; g_cfg.firstCheckSooner=false;
    g_cfg.checkIntervalMin=.5f; g_cfg.minDurationMin=g_cfg.maxDurationMin=1; g_cfg.fadeSeconds=1;
    auto gs=world(); auto paused=gs; paused.sta0=sta::PAUSE;
    WeatherSystem original; original.Init(); original.ConfigurePersistence(file);
    original.Update(paused,.1f,1);
    check(GetFileAttributesW(file.c_str())==INVALID_FILE_ATTRIBUTES,"menu cannot overwrite/create checkpoint");
    g_cfg.persistWeather=false; original.Update(gs,.1f,1);
    check(GetFileAttributesW(file.c_str())==INVALID_FILE_ATTRIBUTES,"disabled persistence writes nothing");
    g_cfg.persistWeather=true;
    WeatherOutput out;
    for(int i=0;i<450;++i) out=original.Update(gs,.1f,1);
    check(out.snowCover>.02f,"natural scheduled snow develops surfaces");
    check(original.SaveState(file),"save natural event"); auto saved=bytes(file);
    WeatherSystem resumed; resumed.Init(); check(resumed.LoadState(file),"load active event");
    check(resumed.SaveState(other)&&bytes(other)==saved,"restart preserves timers, RNG, fade, surfaces and dynamics values exactly");
    GameState title;
    for(int i=0;i<1000;++i) resumed.Update(title,.1f,1);
    check(resumed.SaveState(other)&&bytes(other)==saved,"title/loading time cannot age restored weather before entering world");
    for(int i=0;i<100;++i) resumed.Update(paused,.1f,1);
    check(resumed.SaveState(other)&&bytes(other)==saved,"pause consumes no persistent game time");
    out=resumed.Update(gs,.1f,1); check(!out.announce,"restart does not repeat event alert");
    check(resumed.SaveState(other),"baseline for transactional failures"); auto unchanged=bytes(other);
    auto reject=[&](SavedWeather s){ s.checksum=StateHash(s); write(bad,&s,sizeof(s));
        check(!resumed.LoadState(bad),"invalid state rejected");
        check(resumed.SaveState(other)&&bytes(other)==unchanged,"failed load leaves live state unchanged"); };
    SavedWeather s; memcpy(&s,saved.data(),sizeof(s));
    auto corrupt=s; corrupt.version=99; reject(corrupt);
    corrupt=s; corrupt.zones=Zone_Count+1; reject(corrupt);
    corrupt=s; corrupt.kind=99; reject(corrupt);
    corrupt=s; corrupt.level=std::numeric_limits<float>::quiet_NaN(); reject(corrupt);
    corrupt=s; corrupt.snow[Zone_CityRuins]=1.1f; reject(corrupt);
    corrupt=s; corrupt.left=0; reject(corrupt);
    corrupt=s; corrupt.rng=0; reject(corrupt);
    corrupt=s; corrupt.checksum^=1; write(bad,&corrupt,sizeof(corrupt)); check(!resumed.LoadState(bad),"checksum corruption rejected");
    write(bad,&s,sizeof(s)-1); check(!resumed.LoadState(bad),"truncated state rejected");
    auto extra=saved; extra.push_back(0); write(bad,extra.data(),extra.size()); check(!resumed.LoadState(bad),"trailing data rejected");
    check(!resumed.LoadState(dir+L"missing"),"missing state safely ignored");
    check(CreateDirectoryW((file+L".tmp").c_str(),nullptr)!=0,"block temporary write");
    check(!original.SaveState(file)&&bytes(file)==saved,"write failure retains last good checkpoint");
    RemoveDirectoryW((file+L".tmp").c_str());
    original.SetFrozen(true); check(!original.SaveState(file)&&bytes(file)==saved,"freeze cannot replace ordinary checkpoint");
    original.SetFrozen(false); original.SetPreviewZone(Zone_Desert); check(!original.SaveState(file),"preview not persisted");
    original.SetPreviewZone(-1); original.Force(EventKind::Storm); check(!original.SaveState(file),"debug forcing not persisted");
    // Both active snow and a residual melting/fade-out state survive a restart.
    WeatherSystem fading; fading.Init(); check(fading.LoadState(other),"restore for fading case");
    g_cfg.chance=0;
    for(int i=0;i<460;++i) out=fading.Update(gs,.1f,1);
    check(fading.SaveState(file),"save fading/residual surfaces");
    WeatherSystem after; after.Init(); check(after.LoadState(file)&&after.SaveState(other)&&bytes(other)==bytes(file),"residual checkpoint roundtrip");
    for(auto p:{file,other,bad})DeleteFileW(p.c_str()); RemoveDirectoryW(name);
    puts("PASS: weather checkpoint restart, pause, opt-out, corruption/version/bounds, atomic failure and test isolation");
}
