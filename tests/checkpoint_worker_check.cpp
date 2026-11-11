#define NW_CHECKPOINT_TESTING
#include "../src/plugin/weather.cpp"
#include <cstdlib>
namespace nw { Config g_cfg; }
using namespace nw;
static void check(bool ok,const char* message) {if(!ok){fprintf(stderr,"FAIL: %s\n",message);exit(1);}}
static SavedWeather snapshot(uint32_t rng) {
    SavedWeather s={}; s.magic=0x5453574Eu; s.version=1; s.zones=Zone_Count;
    s.rng=rng; s.fade=60; s.nextCheck=300; s.swell=s.gust=1; s.checksum=StateHash(s); return s;
}
static SavedWeather read(const std::wstring& path) {
    SavedWeather s={}; FILE* f=_wfopen(path.c_str(),L"rb"); check(f!=nullptr,"checkpoint exists");
    check(fread(&s,1,sizeof(s),f)==sizeof(s),"full checkpoint"); fclose(f);
    check(s.checksum==StateHash(s),"checkpoint checksum valid"); return s;
}
struct ReleaseGate { HANDLE waiting,release; DWORD result=WAIT_FAILED; };
static DWORD WINAPI ReleaseWhenWaiting(void* context) {
    auto* gate=(ReleaseGate*)context;
    gate->result=WaitForSingleObject(gate->waiting,5000);
    if(gate->result==WAIT_OBJECT_0) SetEvent(gate->release);
    return 0;
}
int main() {
    wchar_t temp[MAX_PATH],name[MAX_PATH]; check(GetTempPathW(MAX_PATH,temp)!=0,"temp path");
    check(GetTempFileNameW(temp,L"nwa",0,name)!=0,"unique fixture"); DeleteFileW(name);
    check(CreateDirectoryW(name,nullptr)!=0,"fixture directory");
    std::wstring file=std::wstring(name)+L"\\weather.state";
    testWriterEntered=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    testWriterRelease=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    check(testWriterEntered && testWriterRelease,"controlled I/O gates");
    auto first=snapshot(11); check(QueueSnapshot(file,first),"first background snapshot accepted");
    check(WaitForSingleObject(testWriterEntered,5000)==WAIT_OBJECT_0,"writer reached controlled disk boundary");
    check(testWriterThreadId!=GetCurrentThreadId(),"disk I/O runs on a different thread");
    check(!WaitSnapshotIdle(5) && !strcmp(SnapshotStatus(),"pending"),"bounded idle wait times out during slow I/O");
    auto superseded=snapshot(22), latest=snapshot(33);
    check(QueueSnapshot(file,superseded) && QueueSnapshot(file,latest),"publisher does not wait behind slow disk");
    latest.rng=99; latest.checksum=StateHash(latest); // caller storage may change immediately
    SetEvent(testWriterRelease);
    check(WaitSnapshotIdle(5000) && SnapshotHealthy(),"writer drains after I/O resumes");
    check(testWriterCalls==2 && read(file).rng==33,"one replaceable pending slot, immutable copy, newest snapshot wins");
    check(!strcmp(SnapshotStatus(),"idle"),"successful queue reports idle");
    CloseHandle(testWriterEntered); CloseHandle(testWriterRelease);
    testWriterEntered=testWriterRelease=nullptr;
    check(CreateDirectoryW((file+L".tmp").c_str(),nullptr)!=0,"block temporary file creation");
    check(QueueSnapshot(file,snapshot(44)) && WaitSnapshotIdle(5000),"failed worker still completes its job");
    check(!SnapshotHealthy() && !strcmp(SnapshotStatus(),"error") && read(file).rng==33,"write failure retains last good file and reports error");
    RemoveDirectoryW((file+L".tmp").c_str());
    check(QueueSnapshot(file,snapshot(55)) && WaitSnapshotIdle(5000) && SnapshotHealthy() && read(file).rng==55,
          "later checkpoint recovers after disk error");
    testSubmitFailure=true;
    check(!QueueSnapshot(file,snapshot(66)) && WaitSnapshotIdle(50) && !SnapshotHealthy(),"thread-pool submission failure cannot leave writer stuck active");
    check(read(file).rng==55,"submission failure leaves durable file untouched");
    check(QueueSnapshot(file,snapshot(77)) && WaitSnapshotIdle(5000) && SnapshotHealthy() && read(file).rng==77,"submission failure permits future retry");
    check(!QueueSnapshot(std::wstring(1024,L'x'),snapshot(88)) && WaitSnapshotIdle(50),"oversized path rejected without pending work");
    // The unchanged format is consumable by the real loader after asynchronous writes.
    WeatherSystem resumed; resumed.Init(); check(resumed.LoadState(file),"real scheduler loads the async file");
    std::wstring other=std::wstring(name)+L"\\explicit.state";
    for(bool saving:{false,true}) {
        WeatherSystem owner; owner.Init();
        check(owner.SaveState(other),"capture explicit save's own expected snapshot");
        auto expected=read(other);
        testWriterEntered=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        testWriterRelease=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        testIdleWaitEntered=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        check(testWriterEntered && testWriterRelease && testIdleWaitEntered,"explicit API barriers");
        check(QueueSnapshot(file,snapshot(111)),"block older write before explicit API");
        check(WaitForSingleObject(testWriterEntered,5000)==WAIT_OBJECT_0,"older write reached disk gate");
        check(QueueSnapshot(file,snapshot(222)),"newer write pending before explicit API");
        ReleaseGate gate{testIdleWaitEntered,testWriterRelease};
        HANDLE helper=CreateThread(nullptr,0,ReleaseWhenWaiting,&gate,0,nullptr);
        check(helper!=nullptr,"barrier release helper");
        // The API remains on the owning thread. Only the helper releases the disk gate,
        // and only after observing that the API actually entered its idle barrier.
        bool ok=saving?owner.SaveState(file):owner.LoadState(file);
        check(WaitForSingleObject(helper,6000)==WAIT_OBJECT_0 && gate.result==WAIT_OBJECT_0,"API entered barrier before helper released disk");
        CloseHandle(helper); check(ok && WaitSnapshotIdle(5000),"explicit API succeeds after draining pending snapshots");
        CloseHandle(testWriterEntered); CloseHandle(testWriterRelease); CloseHandle(testIdleWaitEntered);
        testWriterEntered=testWriterRelease=testIdleWaitEntered=nullptr;
        if(saving) {
            auto actual=read(file);
            check(memcmp(&actual,&expected,sizeof(actual))==0,"explicit SaveState remains durable after older/newer queued writes finish");
        } else {
            check(owner.SaveState(other) && read(other).rng==222,"LoadState observes newest drained snapshot, not earlier durable state");
        }
    }
    DeleteFileW(file.c_str()); DeleteFileW(other.c_str()); RemoveDirectoryW(name);
    puts("PASS: async checkpoint thread, bounded/coalesced immutable queue, slow disk, timeout, failure/recovery and load compatibility");
}
