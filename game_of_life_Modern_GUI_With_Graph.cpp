#include <windows.h>
#include <omp.h>
#include <cstdint>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <cstring>

//GUI controls
#define ID_MODE 101
#define ID_THREADS 102
#define ID_GRID 103
#define ID_GENS 104
#define ID_SCHEDULE 105
#define ID_RUN 106
#define ID_OUTPUT 107
#define ID_BOARD 108
#define ID_CLEAR 109
#define ID_RERUN 110
#define ID_CHART 111
#define ID_CLEAR_GRAPH 112


//globals GUI controls and program state. This stores  and handles GUI elements, fonts, brushes, aand previous runs
HWND hMode,hThreads,hGrid,hGens,hSchedule,hOutput,hBoard,hInfo,hPremise,hChart;
HWND hResCurrent,hResPerf,hResCompare,hResBody1,hResBody2,hResBody3;
HFONT fontNormal,fontBold,fontTitle,fontSmall,fontResult,fontResultBold,fontButtonSmall;
HBRUSH brushBackground, brushResults;
std::vector<uint8_t> shownGrid;
int shownSize=0;
// Throughput history belongs to one controlled workload (same grid and generations)
struct ThroughputPoint { int threads; double millionCellsPerSecond; bool serial; };
std::vector<ThroughputPoint> throughputHistory;
int chartGridSize=0, chartGenerations=0;

bool havePrevious=false; double previousSeconds=0.0, previousRate=0.0; unsigned long long runCounter=0;
std::vector<uint8_t> savedStartGrid; unsigned int savedSeed=0; int savedGridSize=0;

//GUI color def's. These colors are used throughout the project
COLORREF NAVY=RGB(24,42,67), BLUE=RGB(38,112,206), BG=RGB(244,247,250), CARD=RGB(255,255,255);
COLORREF GREEN=RGB(35,170,92), DEAD=RGB(226,232,238), TEXT=RGB(33,43,54), MUTED=RGB(100,112,125);

//Grid Index and edge wrapping. ocnverts row/column coords into an array
static inline int idx(int r,int c,int rows,int cols){r=(r+rows)%rows;c=(c+cols)%cols;return r*cols+c;}

//processes one complete generation using a single CPU thread...each cell counts its 8 neighbors and applies life rules
void step_serial(const std::vector<uint8_t>&cur,std::vector<uint8_t>&next,int rows,int cols){for(int r=0;r<rows;++r)for(int c=0;c<cols;++c){int n=0;for(int dr=-1;dr<=1;++dr)for(int dc=-1;dc<=1;++dc)if(dr||dc)n+=cur[idx(r+dr,c+dc,rows,cols)];uint8_t a=cur[r*cols+c];next[r*cols+c]=(n==3||(a&&n==2))?1:0;}}

//OPENMP parallel game of life, performs the same clacl as the serial version but divides grid rows among multiple OpenMP cpu threads
void step_omp(const std::vector<uint8_t>&cur,std::vector<uint8_t>&next,int rows,int cols,bool dyn){if(dyn){
#pragma omp parallel for schedule(dynamic)

for(int r=0;r<rows;++r)for(int c=0;c<cols;++c){int n=0;for(int dr=-1;dr<=1;++dr)for(int dc=-1;dc<=1;++dc)if(dr||dc)n+=cur[idx(r+dr,c+dc,rows,cols)];uint8_t a=cur[r*cols+c];next[r*cols+c]=(n==3||(a&&n==2))?1:0;}}
//rows are divided among threads before processing begins
else{
#pragma omp parallel for schedule(static)
for(int r=0;r<rows;++r)for(int c=0;c<cols;++c){int n=0;for(int dr=-1;dr<=1;++dr)for(int dc=-1;dc<=1;++dc)if(dr||dc)n+=cur[idx(r+dr,c+dc,rows,cols)];uint8_t a=cur[r*cols+c];next[r*cols+c]=(n==3||(a&&n==2))?1:0;}}}
uint64_t checksum(const std::vector<uint8_t>&g){uint64_t h=1469598103934665603ULL;for(uint8_t v:g){h^=v;h*=1099511628211ULL;}return h;}

//gui text reader
std::string getText(HWND h){char b[64]={};GetWindowTextA(h,b,63);return b;}


//serial / openMP control state...enables thread and schedulig controls only when OpenMP mode is chosen. ...serial mode is always set to 1.
void updateModeState(){bool parallel=getText(hMode)=="OpenMP";EnableWindow(hThreads,parallel);EnableWindow(hSchedule,parallel);if(!parallel)SetWindowTextA(hThreads,"1");}

//results display...updates the current run, performance, and previous runs areas after a simulation finishes.
void setResultSections(const std::string& current, const std::string& perf, const std::string& compare){
    SetWindowTextA(hResBody1,current.c_str());
    SetWindowTextA(hResBody2,perf.c_str());
    SetWindowTextA(hResBody3,compare.c_str());
    RedrawWindow(hOutput,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_UPDATENOW);
}

//read user inputs --gets the info from the users input
void runSimulation(bool reuseSameGrid){
    std::string mode=getText(hMode),sched=getText(hSchedule);
    int threads=std::max(1,atoi(getText(hThreads).c_str()));
    int size=std::max(5,atoi(getText(hGrid).c_str()));
    int gens=std::max(1,atoi(getText(hGens).c_str()));
    if(mode=="Serial") threads=1;


    //lets the user know that the sim is currently running.
    SetWindowTextA(hResBody1,"Running simulation... Please wait."); SetWindowTextA(hResBody2,""); SetWindowTextA(hResBody3,""); RedrawWindow(hOutput,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_UPDATENOW);

    std::vector<uint8_t> cur, next((size_t)size*size);
    unsigned int seed=0;
    bool trulyReused = reuseSameGrid && !savedStartGrid.empty() && savedGridSize==size;

    //nre randonm baseline grid... this gens random population with soem cells intially alive and saves the comparisons gfor later.
    if(trulyReused){
        cur=savedStartGrid;
        seed=savedSeed;
    } else {
        std::random_device rd;
        seed=rd() ^ (unsigned int)GetTickCount64() ^ (unsigned int)(++runCounter*2654435761ULL);
        std::mt19937 rng(seed); std::bernoulli_distribution alive(.25);
        cur.resize((size_t)size*size);
        for(auto& c:cur) c=alive(rng)?1:0;
        savedStartGrid=cur; savedSeed=seed; savedGridSize=size;
    }

    //Run all game of life generations... this selects either the OpenMP or serial update function
    omp_set_num_threads(threads);
    double t0=omp_get_wtime();
    for(int g=0;g<gens;++g){
        if(mode=="OpenMP") step_omp(cur,next,size,size,sched=="Dynamic");
        else step_serial(cur,next,size,size);
        cur.swap(next);
    }

    //calcs the performance resutl for the user...
    double sec=omp_get_wtime()-t0;
    double cells=(double)size*size*gens;
    double rate=cells/sec;
    // New baseline begins a new graph. A changed workload also resets the history.
    if(!trulyReused || chartGridSize!=size || chartGenerations!=gens){
        throughputHistory.clear();
        chartGridSize=size; chartGenerations=gens;
    }
    throughputHistory.push_back({threads,rate/1000000.0,mode=="Serial"});
    InvalidateRect(hChart,nullptr,TRUE);

    size_t living=0; for(auto v:cur) living+=v;
    shownGrid=cur; shownSize=size; InvalidateRect(hBoard,nullptr,TRUE);

    std::ostringstream current, perf, compare;
    current<<"Mode: "<<mode<<" | Threads: "<<threads<<" | Grid: "<<size<<" x "<<size<<"\r\n"
           <<"Generations: "<<gens;
    if(mode=="OpenMP") current<<" | Schedule: "<<sched;
    current<<" | Seed: "<<seed<<"\r\n"
           <<"Grid source: "<<(trulyReused?"SAME starting grid":"NEW random starting grid");

    perf<<std::fixed<<std::setprecision(3)
        <<"Time: "<<sec<<" s | Throughput: "<<std::setprecision(0)<<rate<<" cells/s\r\n"
        <<"Living cells: "<<living<<" | Checksum: "<<checksum(cur);

    //compare against previous runs-- this is a feature that shows the user the +/- on the choices. 
    if(havePrevious){
        double timePct=(previousSeconds-sec)/previousSeconds*100.0;
        double ratePct=(rate-previousRate)/previousRate*100.0;
        compare<<std::fixed<<std::setprecision(3)
               <<"Previous: "<<previousSeconds<<" s | Current: "<<sec<<" s\r\n"
               <<"Time: "<<(timePct>=0?"GAIN ":"LOSS ")<<std::setprecision(1)<<std::abs(timePct)<<"% "<<(timePct>=0?"faster":"slower")<<"\r\n"
               <<"Throughput: "<<(ratePct>=0?"GAIN +":"LOSS ")<<ratePct<<"%";
    } else {
        compare<<"No previous run. This run is the baseline.";
    }
    setResultSections(current.str(),perf.str(),compare.str());
    previousSeconds=sec; previousRate=rate; havePrevious=true;
}


// Draws a throughput line chart with labeled axes and markers for each run
LRESULT CALLBACK ChartProc(HWND h,UINT m,WPARAM w,LPARAM l){
    if(m==WM_PAINT){
        PAINTSTRUCT ps; HDC dc=BeginPaint(h,&ps);
        RECT rc; GetClientRect(h,&rc);
        HBRUSH bg=CreateSolidBrush(CARD); FillRect(dc,&rc,bg); DeleteObject(bg);
        SetBkMode(dc,TRANSPARENT);
        SelectObject(dc,fontBold); SetTextColor(dc,NAVY);
        TextOutA(dc,14,12,"THROUGHPUT HISTORY",18);
        SelectObject(dc,fontSmall); SetTextColor(dc,MUTED);
        TextOutA(dc,14,37,"Million cells/second vs. threads",32);
        const int left=60, right=rc.right-22, top=83, bottom=rc.bottom-73;
        if(right>left+20 && bottom>top+20){
            HPEN axes=CreatePen(PS_SOLID,1,RGB(145,158,170));
            HGDIOBJ oldPen=SelectObject(dc,axes);
            MoveToEx(dc,left,top,nullptr);LineTo(dc,left,bottom);LineTo(dc,right,bottom);
            double maxY=1.0;
            int maxThreads=2;
            for(const auto& pt:throughputHistory){maxY=std::max(maxY,pt.millionCellsPerSecond);maxThreads=std::max(maxThreads,pt.threads);}
            maxY*=1.15;
            for(int i=0;i<=4;i++){
                double value=maxY*i/4.0;
                int y=bottom-(bottom-top)*i/4;
                HPEN grid=CreatePen(PS_DOT,1,RGB(223,230,237));SelectObject(dc,grid);
                MoveToEx(dc,left,y,nullptr);LineTo(dc,right,y);
                SelectObject(dc,axes);DeleteObject(grid);
                std::ostringstream label;label<<std::fixed<<std::setprecision(0)<<value;
                std::string text=label.str();
                TextOutA(dc,8,y-8,text.c_str(),(int)text.size());
            }
            auto xFor=[&](int threads){return left+((right-left)*(threads-1))/std::max(1,maxThreads-1);};
            auto yFor=[&](double value){return bottom-(int)((bottom-top)*value/maxY);};
            HPEN line=CreatePen(PS_SOLID,3,GREEN);SelectObject(dc,line);
            bool first=true;
            for(const auto& pt:throughputHistory){
                int x=xFor(pt.threads),y=yFor(pt.millionCellsPerSecond);
                if(!first)LineTo(dc,x,y);else MoveToEx(dc,x,y,nullptr);
                first=false;
            }
            SelectObject(dc,axes);
            for(const auto& pt:throughputHistory){
                int x=xFor(pt.threads),y=yFor(pt.millionCellsPerSecond);
                HBRUSH dot=CreateSolidBrush(pt.serial?BLUE:GREEN);
                HGDIOBJ oldBrush=SelectObject(dc,dot);
                Ellipse(dc,x-5,y-5,x+6,y+6);
                SelectObject(dc,oldBrush);DeleteObject(dot);
                std::string th=std::to_string(pt.threads);
                TextOutA(dc,x-5,bottom+8,th.c_str(),(int)th.size());
            }
            SelectObject(dc,oldPen);DeleteObject(line);DeleteObject(axes);
            SetTextColor(dc,MUTED);
            TextOutA(dc,left,bottom+35,"Threads",7);
        }
        if(throughputHistory.empty()){
            SetTextColor(dc,MUTED);
            TextOutA(dc,64,120,"Run a baseline to start the graph.",34);
        }
        HBRUSH serialBrush=CreateSolidBrush(BLUE),ompBrush=CreateSolidBrush(GREEN);
        RECT b1={14,rc.bottom-31,27,rc.bottom-18},b2={132,rc.bottom-31,145,rc.bottom-18};
        FillRect(dc,&b1,serialBrush);FillRect(dc,&b2,ompBrush);
        DeleteObject(serialBrush);DeleteObject(ompBrush);
        TextOutA(dc,32,rc.bottom-32,"Serial",6);
        TextOutA(dc,150,rc.bottom-32,"OpenMP",6);
        EndPaint(h,&ps);return 0;
    }
    return DefWindowProc(h,m,w,l);
}

LRESULT CALLBACK BoardProc(HWND h,UINT m,WPARAM w,LPARAM l){if(m==WM_PAINT){PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);RECT rc;GetClientRect(h,&rc);HBRUSH white=CreateSolidBrush(CARD);FillRect(dc,&rc,white);DeleteObject(white);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,TEXT);SelectObject(dc,fontBold);TextOutA(dc,18,14,"GAME GRID",9);SelectObject(dc,fontSmall);SetTextColor(dc,MUTED);{const char* lg="Green = alive     Light gray = dead"; TextOutA(dc,18,39,lg,(int)strlen(lg));}
if(shownGrid.empty()){SetTextColor(dc,MUTED);SelectObject(dc,fontNormal);TextOutA(dc,18,82,"Run a simulation to populate the grid.",38);}else{int view=std::min(shownSize,40);int left=18,top=72;int availW=(rc.right-left-18),availH=(rc.bottom-top-45);int cell=std::max(3,std::min(availW/view,availH/view));int board=cell*view;HBRUSH live=CreateSolidBrush(GREEN),dead=CreateSolidBrush(DEAD),line=CreateSolidBrush(RGB(255,255,255));for(int r=0;r<view;r++)for(int c=0;c<view;c++){RECT q={left+c*cell,top+r*cell,left+(c+1)*cell-1,top+(r+1)*cell-1};FillRect(dc,&q,shownGrid[r*shownSize+c]?live:dead);}DeleteObject(live);DeleteObject(dead);DeleteObject(line);SelectObject(dc,fontSmall);SetTextColor(dc,MUTED);std::string note=shownSize>40?"Showing top-left 40 x 40 cells of the full grid.":"Showing the full grid.";TextOutA(dc,left,top+board+12,note.c_str(),(int)note.size());}EndPaint(h,&ps);return 0;}return DefWindowProc(h,m,w,l);}

void label(HWND h,const char*name,const char*help,int y){HWND a=CreateWindowA("STATIC",name,WS_CHILD|WS_VISIBLE,28,y,135,22,h,0,0,0);SendMessage(a,WM_SETFONT,(WPARAM)fontBold,TRUE);HWND b=CreateWindowA("STATIC",help,WS_CHILD|WS_VISIBLE,28,y+23,300,32,h,0,0,0);SendMessage(b,WM_SETFONT,(WPARAM)fontSmall,TRUE);}


//this is the main windows message handler.. most of the secondary info is housed here.
LRESULT CALLBACK WndProc(HWND h,UINT m,WPARAM w,LPARAM l){switch(m){case WM_CREATE:{brushBackground=CreateSolidBrush(BG); brushResults=CreateSolidBrush(CARD); fontNormal=CreateFontA(18,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,"Segoe UI");fontBold=CreateFontA(18,0,0,0,FW_SEMIBOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,"Segoe UI");fontTitle=CreateFontA(27,0,0,0,FW_BOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,"Segoe UI");fontSmall=CreateFontA(15,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,"Segoe UI"); fontResult=CreateFontA(14,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,"Segoe UI"); fontResultBold=CreateFontA(14,0,0,0,FW_BOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,"Segoe UI"); fontButtonSmall=CreateFontA(13,0,0,0,FW_SEMIBOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,"Segoe UI");
HWND title=CreateWindowA("STATIC","Conway's Game of Life",WS_CHILD|WS_VISIBLE,28,18,430,35,h,0,0,0);SendMessage(title,WM_SETFONT,(WPARAM)fontTitle,TRUE);HWND sub=CreateWindowA("STATIC","CSI 4650 Parallel Computing Performance Demonstration",WS_CHILD|WS_VISIBLE,30,54,500,25,h,0,0,0);SendMessage(sub,WM_SETFONT,(WPARAM)fontSmall,TRUE);
HWND section=CreateWindowA("STATIC","SIMULATION SETTINGS",WS_CHILD|WS_VISIBLE,28,98,260,24,h,0,0,0);SendMessage(section,WM_SETFONT,(WPARAM)fontBold,TRUE);
hPremise=CreateWindowA("STATIC","PREMISE / WHAT YOU ARE SEEING\r\nConway's Game of Life is a cell simulation. Green cells are alive and light-gray cells are dead.\r\nEach generation, every cell checks its 8 neighbors: a live cell survives with 2-3 live neighbors, and a dead cell becomes alive with exactly 3.\r\nThe project compares the same algorithm in Serial and OpenMP modes to show how parallel CPU threads affect execution time and throughput.",WS_CHILD|WS_VISIBLE|WS_BORDER|SS_LEFT,520,18,515,148,h,0,0,0);SendMessage(hPremise,WM_SETFONT,(WPARAM)fontSmall,TRUE);
label(h,"Mode","Serial = 1 thread; OpenMP = parallel processing",135);hMode=CreateWindowA("COMBOBOX","",WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST,350,136,135,180,h,(HMENU)ID_MODE,0,0);SendMessageA(hMode,CB_ADDSTRING,0,(LPARAM)"Serial");SendMessageA(hMode,CB_ADDSTRING,0,(LPARAM)"OpenMP");SendMessage(hMode,CB_SETCURSEL,0,0);
label(h,"Threads","Number of OpenMP threads used to divide grid rows",198);hThreads=CreateWindowA("EDIT","1",WS_CHILD|WS_VISIBLE|WS_BORDER|ES_NUMBER,350,199,135,28,h,(HMENU)ID_THREADS,0,0);
label(h,"Grid size","512 creates a 512 x 512 grid = 262,144 cells",261);hGrid=CreateWindowA("COMBOBOX","",WS_CHILD|WS_VISIBLE|CBS_DROPDOWN,350,262,135,180,h,(HMENU)ID_GRID,0,0);for(auto s:{"256","512","1024","2048"})SendMessageA(hGrid,CB_ADDSTRING,0,(LPARAM)s);SetWindowTextA(hGrid,"512");
label(h,"Generations","Number of times the entire grid is updated",324);hGens=CreateWindowA("EDIT","20",WS_CHILD|WS_VISIBLE|WS_BORDER|ES_NUMBER,350,325,135,28,h,(HMENU)ID_GENS,0,0);
label(h,"OpenMP schedule","Static = fixed row assignment; Dynamic = assigns rows as threads finish",387);hSchedule=CreateWindowA("COMBOBOX","",WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST,350,388,135,180,h,(HMENU)ID_SCHEDULE,0,0);SendMessageA(hSchedule,CB_ADDSTRING,0,(LPARAM)"Static");SendMessageA(hSchedule,CB_ADDSTRING,0,(LPARAM)"Dynamic");SendMessage(hSchedule,CB_SETCURSEL,0,0);
HWND run=CreateWindowA("BUTTON","New Random Grid\r\n(Create Baseline)",WS_CHILD|WS_VISIBLE|BS_DEFPUSHBUTTON|BS_MULTILINE,28,456,226,48,h,(HMENU)ID_RUN,0,0);SendMessage(run,WM_SETFONT,(WPARAM)fontButtonSmall,TRUE); HWND rerun=CreateWindowA("BUTTON","Rerun Same Grid\r\n(Compare Performance)",WS_CHILD|WS_VISIBLE|BS_MULTILINE,260,456,226,48,h,(HMENU)ID_RERUN,0,0);SendMessage(rerun,WM_SETFONT,(WPARAM)fontButtonSmall,TRUE);
HWND rs=CreateWindowA("STATIC","RESULTS",WS_CHILD|WS_VISIBLE,28,534,180,24,h,0,0,0);SendMessage(rs,WM_SETFONT,(WPARAM)fontBold,TRUE); HWND clr=CreateWindowA("BUTTON","Clear Results",WS_CHILD|WS_VISIBLE,330,528,155,32,h,(HMENU)ID_CLEAR,0,0);SendMessage(clr,WM_SETFONT,(WPARAM)fontNormal,TRUE); hOutput=CreateWindowA("STATIC","",WS_CHILD|WS_VISIBLE|WS_BORDER,28,570,457,337,h,(HMENU)ID_OUTPUT,0,0); hResCurrent=CreateWindowA("STATIC","CURRENT RUN",WS_CHILD|WS_VISIBLE,8,8,430,18,hOutput,0,0,0); hResBody1=CreateWindowA("STATIC","Click New Random Grid (Create Baseline) to begin.",WS_CHILD|WS_VISIBLE,8,27,430,48,hOutput,0,0,0); hResPerf=CreateWindowA("STATIC","PERFORMANCE",WS_CHILD|WS_VISIBLE,8,82,430,18,hOutput,0,0,0); hResBody2=CreateWindowA("STATIC","",WS_CHILD|WS_VISIBLE,8,101,430,42,hOutput,0,0,0); hResCompare=CreateWindowA("STATIC","VS PREVIOUS RUN",WS_CHILD|WS_VISIBLE,8,150,430,18,hOutput,0,0,0); hResBody3=CreateWindowA("STATIC","",WS_CHILD|WS_VISIBLE,8,169,430,70,hOutput,0,0,0); for(HWND x:{hResCurrent,hResPerf,hResCompare})SendMessage(x,WM_SETFONT,(WPARAM)fontResultBold,TRUE); for(HWND x:{hResBody1,hResBody2,hResBody3})SendMessage(x,WM_SETFONT,(WPARAM)fontResult,TRUE);

WNDCLASSA bc={};bc.lpfnWndProc=BoardProc;bc.hInstance=(HINSTANCE)GetWindowLongPtr(h,GWLP_HINSTANCE);bc.lpszClassName="LifeBoard";bc.hCursor=LoadCursor(0,IDC_ARROW);RegisterClassA(&bc);hBoard=CreateWindowA("LifeBoard","",WS_CHILD|WS_VISIBLE|WS_BORDER,520,178,515,500,h,(HMENU)ID_BOARD,0,0); WNDCLASSA cc={};cc.lpfnWndProc=ChartProc;cc.hInstance=(HINSTANCE)GetWindowLongPtr(h,GWLP_HINSTANCE);cc.lpszClassName="LifeThroughputChart";cc.hCursor=LoadCursor(0,IDC_ARROW);RegisterClassA(&cc);
  hChart=CreateWindowA("LifeThroughputChart","",WS_CHILD|WS_VISIBLE|WS_BORDER,1060,178,350,560,h,(HMENU)ID_CHART,0,0);
  HWND clearChart=CreateWindowA("BUTTON","Clear Graph",WS_CHILD|WS_VISIBLE,1060,755,350,36,h,(HMENU)ID_CLEAR_GRAPH,0,0);SendMessage(clearChart,WM_SETFONT,(WPARAM)fontNormal,TRUE);
  hInfo=CreateWindowA("STATIC","WHAT TO EXPECT\r\nMode: Serial = 1-thread baseline; OpenMP = parallel threads.\r\nThreads: More threads can improve speed, but overhead can limit gains.\r\nGrid size: Larger grids process more cells and usually take longer.\r\nGenerations: More generations repeat the full-grid update more times.\r\nSchedule: Static fixes row assignments; Dynamic assigns work as threads finish.\r\nNew Random Grid (Create Baseline) starts a fresh population. Rerun Same Grid (Compare Performance) reuses that starting grid so timing changes can be compared fairly.",WS_CHILD|WS_VISIBLE|WS_BORDER|SS_LEFT,520,692,515,215,h,0,0,0);SendMessage(hInfo,WM_SETFONT,(WPARAM)fontSmall,TRUE);
for(HWND x:{hMode,hThreads,hGrid,hGens,hSchedule})SendMessage(x,WM_SETFONT,(WPARAM)fontNormal,TRUE);updateModeState();return 0;}
case WM_COMMAND:if(LOWORD(w)==ID_CLEAR_GRAPH){throughputHistory.clear();InvalidateRect(hChart,nullptr,TRUE);return 0;}if(LOWORD(w)==ID_RUN){runSimulation(false);return 0;} if(LOWORD(w)==ID_RERUN){if(savedStartGrid.empty()){MessageBoxA(h,"Create a baseline first with New Random Grid.","No saved grid",MB_OK|MB_ICONINFORMATION);}else{runSimulation(true);}return 0;} if(LOWORD(w)==ID_CLEAR){SetWindowTextA(hResBody1,""); SetWindowTextA(hResBody2,""); SetWindowTextA(hResBody3,""); RedrawWindow(hOutput,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_UPDATENOW); havePrevious=false; previousSeconds=0.0; previousRate=0.0; return 0;} if(LOWORD(w)==ID_MODE&&HIWORD(w)==CBN_SELCHANGE){updateModeState();return 0;}break;case WM_CTLCOLORSTATIC:{HDC dc=(HDC)w; HWND control=(HWND)l; SetTextColor(dc,TEXT); if(control==hOutput || control==hInfo || control==hPremise || control==hResCurrent || control==hResPerf || control==hResCompare || control==hResBody1 || control==hResBody2 || control==hResBody3){SetBkMode(dc,OPAQUE); SetBkColor(dc,CARD); return (LRESULT)brushResults;} SetBkMode(dc,TRANSPARENT); return (LRESULT)GetStockObject(HOLLOW_BRUSH);}case WM_ERASEBKGND:{RECT rc;GetClientRect(h,&rc);FillRect((HDC)w,&rc,brushBackground);return 1;}case WM_DESTROY:DeleteObject(brushBackground); DeleteObject(brushResults); PostQuitMessage(0);return 0;}return DefWindowProc(h,m,w,l);}

//WIndows app entry point... registers the apps main window opens the gui and processes windows messages until the prog is closed.
int WINAPI WinMain(HINSTANCE hi,HINSTANCE,LPSTR,int show){WNDCLASSA wc={};wc.lpfnWndProc=WndProc;wc.hInstance=hi;wc.lpszClassName="CSI4650ModernLife";wc.hCursor=LoadCursor(0,IDC_ARROW);wc.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);RegisterClassA(&wc);HWND h=CreateWindowA(wc.lpszClassName,"CSI 4650 - Conway's Game of Life",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,CW_USEDEFAULT,CW_USEDEFAULT,1450,970,0,0,hi,0);ShowWindow(h,show);UpdateWindow(h);MSG msg;while(GetMessage(&msg,0,0,0)){TranslateMessage(&msg);DispatchMessage(&msg);}return 0;}
