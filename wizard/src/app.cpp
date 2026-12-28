#include "app.h"
#include "cal_navigation.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <commdlg.h>
#include <io.h>
App gApp;
#include "app_reused.inc"
void App::init() {
    cal.clear(); ecu.setPort(&serial); ecu.initThread(); logState.init();
    comPorts=SerialPort::enumerate(); loadRecentFiles(); loadAutotuneSettings(); loadDeveloperMode(); openToolTab(OpenTab::AUTOTUNE); openToolTab(OpenTab::DIAGNOSTICS); openDashboardTab();
}
void App::guardedClose() {
    if(ecuBusy()) { snprintf(statusLine,sizeof(statusLine),"Wait for the ECU operation to finish"); return; }
    pendingAction=PendingAction::Close;
    if(!cal.dirty) performPending();
}
void App::guardedOpen() { pendingAction=PendingAction::Open; if(!cal.dirty) performPending(); }
void App::performPending() {
    auto p=pendingAction; pendingAction=PendingAction::None;
    if(p==PendingAction::Close) DestroyWindow(hwnd);
    if(p==PendingAction::Open) fileOpen();
    if(p==PendingAction::Read) ecuRead();
}
void App::fileOpen() {
    char path[260]={};
    if(!FileDialog(path,sizeof(path),false)) return;
    if(!cal.loadFromFile(path)) { snprintf(statusLine,sizeof(statusLine),"Expected a 3072-byte schema-5 calibration"); return; }
    undo.clear(); ecuSynced=false; liveTuning=false; addRecentFile(path);
    autotune.clear(); autotune.baselineValid=false; autotuneReferenceValid=false;
    snprintf(statusLine,sizeof(statusLine),"Opened %s",path);
}
void App::fileCompare() {
    char path[260]={}; CalBuffer other;
    if(!FileDialog(path,sizeof(path),false)) return;
    if(!other.loadFromFile(path)) { snprintf(statusLine,sizeof(statusLine),"Compare requires a schema-5 calibration"); return; }
    memcpy(compareData,other.data,CAL_SIZE); compareActive=true;
}
void App::connect() {
    if(selectedPort<0 || selectedPort>=int(comPorts.size())) return;
    if(!serial.open(comPorts[selectedPort].c_str())) { snprintf(statusLine,sizeof(statusLine),"Could not open serial port"); return; }
    Capabilities caps; MonitorData m;
    if(!ecu.capabilities(caps)) {
        serial.close(); snprintf(statusLine,sizeof(statusLine),"Unsupported calibration protocol"); return;
    }
    diagnostics={};
    updateOnly=!ecu.readMonitor(m);
    ecuSynced=false; liveTuning=false; ecu.clearMonitorUpdates(); ecu.resetMonitorFailCount();
    if(updateOnly) {
        snprintf(statusLine,sizeof(statusLine),"Connected for tune backup and firmware update; compatible live frame required for tuning");
    } else {
        ecu.monitor=m; monitorLastUpdateTick=GetTickCount(); if(!updateOnly) ecu.startMonitor();
        snprintf(statusLine,sizeof(statusLine),"Connected to %s",serial.portName.c_str());
    }
}
void App::disconnect() {
    if(!ecu.stopMonitor()) { snprintf(statusLine,sizeof(statusLine),"Monitor is still stopping"); return; }
    serial.close(); ecu.clearMonitorUpdates(); ecuSynced=false; liveTuning=false;
    ecu.monitor.valid=false; autotune.clear(); autotune.collecting=false; autotune.settings.autoApply=false;
    snprintf(statusLine,sizeof(statusLine),"Disconnected");
}
bool App::beginOperation(Operation op) {
    if(ecuBusy() || !serial.isOpen()) return false;
    if(updateOnly && op!=Operation::Read) {
        snprintf(statusLine,sizeof(statusLine),"Update firmware before tuning with this live-frame version"); return false;
    }
    if(op!=Operation::Save && !CreateCalibrationBackup(cal,op==Operation::Read?"before-read":"before-write")) {
        snprintf(statusLine,sizeof(statusLine),"Could not create calibration backup"); return false;
    }
    // Statistics survive transfers; syncAutotune resets cells whose VE changes.
    autotune.resetHistory();
    if(!ecu.stopMonitor()) return false;
    ecu.clearMonitorUpdates();
    bool ok=false;
    if(op==Operation::Read || op==Operation::Compare) ok=transfer.read(ecu,op==Operation::Compare);
    if(op==Operation::Write) {
        Capabilities c;
        if(!ecu.capabilities(c) || c.generation!=baselineGeneration) ecuSynced=false;
        ok=transfer.write(ecu,cal,ecuData,ecuSynced);
    }
    if(op==Operation::Save) ok=transfer.save(ecu);
    snprintf(statusLine,sizeof(statusLine),"%s",transfer.message.c_str());
    if(ok) { operation=op; transferState=TransferState::Active; }
    else if(!updateOnly) ecu.startMonitor();
    return ok;
}
void App::ecuRead() { beginOperation(Operation::Read); }
bool App::ecuWrite() { return beginOperation(ecuSynced?Operation::Write:Operation::Compare); }
void App::ecuSave() { liveTuning=false; beginOperation(Operation::Save); }
void App::firmwareFlashSelect() {
    char path[260]={}; std::string error;
    if(!FileDialog(path,sizeof(path),false)) return;
    if(!LoadAndValidateFirmwareImage(path,pendingFirmwareImage,pendingFirmwareInfo,error)) {
        snprintf(statusLine,sizeof(statusLine),"%s",error.c_str()); return;
    }
    confirmFirmwareFlash=true;
}
void App::beginFlash() {
    if(!ecu.stopMonitor()) return;
    Capabilities c; TpsSnapshot snapshot;
    // Snapshot stopped-state is independent of compact-frame revision. This
    // permits upgrading a previous standalone image without misdecoding v1.
    if(!ecu.capabilities(c) || !ecu.tpsSnapshot(snapshot) || !(snapshot.flags&2)) {
        snprintf(statusLine,sizeof(statusLine),"Flashing requires a fresh stopped-engine report");
        if(!updateOnly) ecu.startMonitor(); return;
    }
    liveTuning=false; ecuSynced=false; ecu.clearMonitorUpdates();
    flashCompletionHandled=!firmwareFlasher.start(&ecu,pendingFirmwareImage,pendingFirmwareInfo);
}
void App::update(float dt) {
    elapsed+=dt;
    if(logState.recording) logState.recordingElapsed+=dt;
    if(firmwareFlasher.busy()) { snprintf(statusLine,sizeof(statusLine),"%s",firmwareFlasher.status().c_str()); return; }
    if(!flashCompletionHandled) {
        firmwareFlasher.joinIfFinished(); flashCompletionHandled=true;
        disconnect(); snprintf(statusLine,sizeof(statusLine),"%s Reconnect to continue.",firmwareFlasher.status().c_str());
    }
    if(diagnostics.busy()) {
        diagnostics.step(ecu,GetTickCount64());
        snprintf(statusLine,sizeof(statusLine),"%s",diagnostics.message.c_str());
        if(!diagnostics.busy() && serial.isOpen() && !updateOnly) ecu.startMonitor();
        return;
    }
    if(transfer.busy()) {
        transfer.step(ecu);
        snprintf(statusLine,sizeof(statusLine),"%s",transfer.message.c_str());
        if(!transfer.busy()) {
            transferState=TransferState::Idle;
            const bool success=transfer.phase==TuneTransfer::Phase::Complete;
            if(success && operation!=Operation::Save) {
                memcpy(ecuData,transfer.image.data(),CAL_SIZE); ecuSynced=true;
                baselineGeneration=transfer.verifiedGeneration();
                if(operation==Operation::Read) {
                    memcpy(cal.data,ecuData,CAL_SIZE); cal.loaded=true; cal.markClean(); cal.filePath[0]=0; undo.clear();
                    autotune.baselineValid=false;
                }
            } else if(!success) { ecuSynced=false; liveTuning=false; }
            if(success && operation==Operation::Compare) { beginOperation(Operation::Write); return; }
            if(!updateOnly) ecu.startMonitor();
        }
        return;
    }
    syncAutotune();
    // Take every frame received since the last UI frame, each at the time its
    // reply arrived (mapped onto the UI clock), not when the UI got to it.
    if(ecu.drainMonitorSamples(monitorBatch)) {
        LARGE_INTEGER now,frequency; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&frequency);
        const AutoTuneContext context=autotuneContext();
        for(const MonitorSample& sample:monitorBatch) {
            const double age=double(now.QuadPart-sample.receivedQpc)/double(frequency.QuadPart);
            const double time=double(elapsed)-(age>0 ? age : 0.0);
            logState.pushSample(sample.data,time);
            autotune.sample(sample.data,float(time),context);
        }
        const MonitorData& m=monitorBatch.back().data;
        ecu.monitor=m; monitorLastUpdateTick=GetTickCount();
        if(ecuSynced && baselineGeneration!=m.generation) { ecuSynced=false; liveTuning=false; }
        // In developer mode, read the knock fault cause once when the live flag rises:
        // the ECU clears it when the engine stops.
        const bool knockFault=m.knockAvailable && (m.knockFlags&16);
        if(knockFault && !knockFaultSeen && developerMode) readKnockDetail(false,true);
        knockFaultSeen=knockFault;
    }
    if(knockJobPolling && GetTickCount64()>=knockJobNextPoll) {
        knockJobNextPoll=GetTickCount64()+500;
        if(!readKnockDetail(true,true) || knockDetail.jobState!=1) knockJobPolling=false;
    }
    if(autotune.settings.autoApply) {
        const char* stop=nullptr;
        if(!autotune.settings.advanced || !autotune.collecting) stop="Auto-apply off";
        else if(!liveTuning || !ecuSynced || !serial.isOpen()) stop="Auto-apply stopped: Live tuning is off or the calibration no longer matches the ECU";
        else if(autotune.settings.mode!=autotuneApplyMode || ecuData[0x600]!=autotuneApplyOxygen) stop="Auto-apply stopped: feedback mode changed";
        if(stop) { autotune.settings.autoApply=false; snprintf(statusLine,sizeof(statusLine),"%s",stop); }
        else if(elapsed>=autotuneNextApply) {
            // Wait for Live tuning to send the previous application first.
            if(!memcmp(cal.data,ecuData,CAL_SIZE)) {
                const int n=applyAutotuneProposals(true);
                if(n) snprintf(statusLine,sizeof(statusLine),"Auto-apply: %d VE cells updated",n);
            }
            autotuneNextApply=elapsed+autotune.settings.autoApplyInterval;
        }
    }
    if(serial.isOpen() && ecu.getMonitorFailCount()>=10) {
        disconnect(); snprintf(statusLine,sizeof(statusLine),"Connection lost or unsupported live frame; reconnect and read ECU");
    }
    if(liveTuning && ecuSynced && cal.loaded && serial.isOpen()) {
        auto changes=BuildDirtyRanges(cal.data,ecuData,true);
        if(!changes.empty()) {
            if(changes.back().end<=0x400) { if(!ecuWrite()) liveTuning=false; }
            else { liveTuning=false; snprintf(statusLine,sizeof(statusLine),"Live tuning paused: use Write active tune for settings or axes"); }
        }
    }
}
void App::drawUI() {
    const bool busy=ecuBusy();
    if(ImGui::BeginMainMenuBar()) {
        ImGui::BeginDisabled(busy);
        if(ImGui::BeginMenu("File")) {
            if(ImGui::MenuItem("Open tune...","Ctrl+O")) guardedOpen();
            if(ImGui::MenuItem("Save file","Ctrl+S",false,cal.loaded)) fileSave();
            if(ImGui::MenuItem("Save file as...",nullptr,false,cal.loaded)) fileSaveAs();
            if(ImGui::MenuItem("Compare tune...",nullptr,false,cal.loaded)) fileCompare();
            if(ImGui::MenuItem("Clear comparison",nullptr,false,compareActive)) compareActive=false;
            if(ImGui::MenuItem("Open CSV log...")) openLogViewer();
            ImGui::EndMenu();
        }
        if(ImGui::BeginMenu("ECU")) {
            if(ImGui::MenuItem("Read calibration",nullptr,false,serial.isOpen())) { pendingAction=PendingAction::Read; if(!cal.dirty) performPending(); }
            if(ImGui::MenuItem("Write active tune","Ctrl+W",false,serial.isOpen()&&cal.loaded&&!updateOnly)) ecuWrite();
            if(ImGui::MenuItem("Save tune to ECU flash...",nullptr,false,serial.isOpen()&&ecu.monitor.valid&&ecu.monitor.rpm==0)) confirmSave=true;
            if(ImGui::MenuItem("Update firmware...",nullptr,false,serial.isOpen())) firmwareFlashSelect();
            ImGui::EndMenu();
        }
        if(ImGui::BeginMenu("View")) {
            if(ImGui::MenuItem("Dashboard")) openDashboardTab();
            if(ImGui::MenuItem("Live logging")) openLoggingTab();
            if(ImGui::MenuItem("Diagnostics")) openToolTab(OpenTab::DIAGNOSTICS);
            if(ImGui::MenuItem("Autotune")) openToolTab(OpenTab::AUTOTUNE);
            if(ImGui::MenuItem("Review calibration",nullptr,false,cal.loaded)) showReviewIssues=true;
            if(developerMode && ImGui::MenuItem("Developer tools")) openToolTab(OpenTab::DEVELOPER);
            ImGui::Separator();
            if(ImGui::MenuItem("Developer mode",nullptr,&developerMode)) {
                saveDeveloperMode();
                if(developerMode) openToolTab(OpenTab::DEVELOPER);
                else for(int i=0;i<numTabs;++i) if(tabs[i].type==OpenTab::DEVELOPER) tabs[i].open=false;
            }
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("Adds the Developer tools tab: ECU timing health and the crank capture snapshot.");
            ImGui::Separator();
            const char* names[]={"Workshop","High contrast","Color vision safe"};
            for(int i=0;i<3;++i) if(ImGui::MenuItem(names[i])) { uiTheme=UiTheme(i); ApplyUiTheme(uiTheme,S(1)); }
            ImGui::EndMenu();
        }
        if(ImGui::MenuItem("Help")) help.open();
        if(ImGui::MenuItem("About")) showAbout=true;
        ImGui::EndDisabled(); ImGui::EndMainMenuBar();
    }
    const auto* vp=ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos); ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("Tuning Wizard",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings);
    ImGui::BeginDisabled(busy);
    if(ImGui::Button("Refresh ports")) { comPorts=SerialPort::enumerate(); selectedPort=0; }
    ImGui::SameLine(); ImGui::SetNextItemWidth(S(130));
    const char* selected=selectedPort<int(comPorts.size())?comPorts[selectedPort].c_str():"No ports";
    if(ImGui::BeginCombo("##Port",selected)) {
        for(int i=0;i<int(comPorts.size());++i) if(ImGui::Selectable(comPorts[i].c_str(),i==selectedPort)) selectedPort=i;
        ImGui::EndCombo();
    }
    ImGui::SameLine(); if(ImGui::Button(serial.isOpen()?"Disconnect":"Connect")) { if(serial.isOpen()) disconnect(); else connect(); }
    ImGui::SameLine(); ImGui::BeginDisabled(!ecuSynced||!serial.isOpen()||updateOnly); ImGui::Checkbox("Live tuning",&liveTuning); ImGui::EndDisabled();
    if(updateOnly) { ImGui::SameLine(); ImGui::TextUnformatted("Firmware update required for live tuning"); }
    if(ecu.monitor.valid && ecu.monitor.unsaved()) { ImGui::SameLine(); ImGui::TextColored(ImVec4(1,.8f,.2f,1),"Unsaved ECU tune"); }
    ImGui::EndDisabled();
    ImGui::Separator();
    const float age=monitorLastUpdateTick?(GetTickCount()-monitorLastUpdateTick)*.001f:999;
    MonitorData fresh=ecu.monitor; if(age>=1 || busy) fresh.valid=false;
    const bool monitorFresh=serial.isOpen() && ecu.monitorActive && fresh.valid;
    const float stoichAfr=ecuSynced && baselineGeneration==fresh.generation
        ? ((ecuData[0x912]<<8)|ecuData[0x913])*0.1f : 14.7f;
    const std::string monitorText=InlineDashboardText(fresh,monitorFresh,stoichAfr);
    const float footerWidth=ImGui::GetContentRegionAvail().x;
    const float footerHeight=1.0f+ImGui::GetStyle().ItemSpacing.y*3+
        ImGui::CalcTextSize(statusLine,nullptr,false,footerWidth).y+
        ImGui::CalcTextSize(monitorText.c_str(),nullptr,false,footerWidth).y+
        (busy?ImGui::GetFrameHeightWithSpacing():0.0f);
    const float height=std::max(1.0f,ImGui::GetContentRegionAvail().y-footerHeight);
    ImGui::BeginChild("Navigation",ImVec2(S(235),height),ImGuiChildFlags_Borders);
    ImGui::TextUnformatted("Tuning Wizard");
    if(ImGui::Selectable("Dashboard")) openDashboardTab();
    if(ImGui::Selectable("Live Logging")) openLoggingTab();
    if(ImGui::Selectable("Autotune")) openToolTab(OpenTab::AUTOTUNE);
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##Search","Search calibration...",search,sizeof(search));
    auto visible=[&](const auto& item,const CalibrationPage& page) {
        return CalibrationPageMatches(page.id,item.category,item.name,item.offset) &&
               CalibrationSearchMatches(search,item.category,item.name,item.offset);
    };
    auto hasSettings=[&](const CalibrationPage& page) {
        for(int i=0;i<NUM_SCALARS;++i) if(visible(ALL_SCALARS[i],page)) return true;
        for(int i=0;i<NUM_FLAGS;++i) if(visible(ALL_FLAGS[i],page)) return true;
        for(int i=0;i<NUM_DROPDOWNS;++i) if(visible(ALL_DROPDOWNS[i],page)) return true;
        return false;
    };
    auto pageVisible=[&](const CalibrationPage& page) {
        if(hasSettings(page)) return true;
        for(int i=0;i<NUM_TABLES;++i) if(visible(ALL_TABLES[i],page)) return true;
        return false;
    };
    auto drawPage=[&](const CalibrationPage& page) {
        ImGui::PushID(page.id);
        for(int i=0;i<NUM_TABLES;++i) if(visible(ALL_TABLES[i],page)) {
            const auto& table=ALL_TABLES[i];
            if(ImGui::Selectable(CalibrationTableLabel(table.offset,table.name))) openTable(i);
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s",table.name,table.description);
        }
        if(hasSettings(page) && ImGui::Selectable(page.settingsLabel)) openScalars(page.id);
        ImGui::PopID();
    };
    const char* lastSection="";
    for(int first=0;first<NUM_CALIBRATION_PAGES;) {
        const auto& group=CALIBRATION_PAGES[first];
        int last=first+1;
        while(last<NUM_CALIBRATION_PAGES && !strcmp(CALIBRATION_PAGES[last].group,group.group)) ++last;
        bool any=false;
        for(int i=first;i<last;++i) any|=pageVisible(CALIBRATION_PAGES[i]);
        const bool diagnostics=!strcmp(group.section,"Diagnostics");
        if(any || (diagnostics && CalibrationSearchMatches(search,"DTC thresholds","Fault Viewer",0))) {
            if(strcmp(lastSection,group.section)) { ImGui::SeparatorText(group.section); lastSection=group.section; }
            if(search[0]) ImGui::SetNextItemOpen(true);
            if(ImGui::TreeNodeEx(group.group,first==0?ImGuiTreeNodeFlags_DefaultOpen:0)) {
                if(diagnostics && (!search[0] || CalibrationSearchMatches(search,"DTC thresholds","Fault Viewer",0))) {
                    if(ImGui::Selectable("Fault Viewer")) openToolTab(OpenTab::DIAGNOSTICS);
                }
                ImGui::BeginDisabled(!cal.loaded || busy);
                for(int i=first;i<last;++i) {
                    const auto& page=CALIBRATION_PAGES[i];
                    if(!pageVisible(page)) continue;
                    if(!page.label[0]) drawPage(page);
                    else {
                        if(search[0]) ImGui::SetNextItemOpen(true);
                        if(ImGui::TreeNode(page.label)) { drawPage(page); ImGui::TreePop(); }
                    }
                }
                ImGui::EndDisabled();
                ImGui::TreePop();
            }
        }
        first=last;
    }
    ImGui::EndChild(); ImGui::SameLine();
    ImGui::BeginChild("Editors",ImVec2(0,height));
    if(ImGui::BeginTabBar("Tabs",ImGuiTabBarFlags_Reorderable)) {
        for(int i=0;i<numTabs;++i) {
            auto& t=tabs[i]; if(!t.open) continue;
            const auto* page=FindCalibrationPage(t.categoryFilter);
            std::string label=t.type==OpenTab::TABLE?CalibrationTableLabel(ALL_TABLES[t.tableIndex].offset,ALL_TABLES[t.tableIndex].name):
                t.type==OpenTab::SCALARS||t.type==OpenTab::FLAGS?(page?std::string(page->group)+(page->label[0]?" / "+std::string(page->label):""):t.categoryFilter):
                t.type==OpenTab::DASHBOARD?"Dashboard":t.type==OpenTab::LOGGING?"Logging":
                t.type==OpenTab::DIAGNOSTICS?"Diagnostics":t.type==OpenTab::AUTOTUNE?"Autotune":
                t.type==OpenTab::DEVELOPER?"Developer":logViewers[t.logViewerIndex].tabLabel;
            label+="###tab"+std::to_string(i);
            if(ImGui::BeginTabItem(label.c_str(),&t.open,activeTab==i?ImGuiTabItemFlags_SetSelected:0)) {
                if(activeTab==i) activeTab=-1;
                ImGui::BeginDisabled(busy);
                if(t.type==OpenTab::TABLE && cal.loaded) DrawTableEditor(ALL_TABLES[t.tableIndex],cal,undo,t.editorState,&fresh,compareActive?compareData:nullptr);
                if((t.type==OpenTab::SCALARS||t.type==OpenTab::FLAGS) && cal.loaded) {
                    DrawScalarEditors(t.categoryFilter,cal,undo,serial.isOpen()?&ecu:nullptr);
                    DrawDropdownEditors(t.categoryFilter,cal,undo); DrawFlagEditors(t.categoryFilter,cal,undo);
                }
                ImGui::EndDisabled();
                if(t.type==OpenTab::DASHBOARD) {
                    const unsigned char* gaugeTune=ecuSynced && baselineGeneration==ecu.monitor.generation
                        ? ecuData : cal.loaded ? cal.data : nullptr;
                    int rpmGaugeMax=8000;
                    if(gaugeTune) {
                        const int revLimit=(gaugeTune[0x5DB]<<8)|gaugeTune[0x5DC];
                        if(revLimit>=1500 && revLimit<=10000) rpmGaugeMax=revLimit+1000;
                    }
                    DrawDashboard(fresh,serial.isOpen(),ecu.monitorActive,age,dashboardLayout,
                        ecuSynced && baselineGeneration==fresh.generation && !ecuData[0x600],&logState,rpmGaugeMax);
                }
                if(t.type==OpenTab::LOGGING) DrawLoggingTab(logState,fresh,serial.isOpen(),ecu.monitorActive,age);
                if(t.type==OpenTab::LOG_VIEWER) DrawLogViewer(logViewers[t.logViewerIndex]);
                if(t.type==OpenTab::DIAGNOSTICS) drawDiagnostics();
                if(t.type==OpenTab::AUTOTUNE) drawAutotune();
                if(t.type==OpenTab::DEVELOPER) drawDeveloper();
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }
    ImGui::EndChild(); ImGui::Separator();
    ImGui::TextWrapped("%s",statusLine);
    if(busy) ImGui::ProgressBar(firmwareFlasher.busy()?firmwareFlasher.progress():diagnostics.busy()?diagnostics.progress():transfer.progress());
    if(!monitorFresh) ImGui::PushStyleColor(ImGuiCol_Text,ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s",monitorText.c_str());
    if(!monitorFresh) ImGui::PopStyleColor();
    ImGui::End();
    if(pendingAction!=PendingAction::None) ImGui::OpenPopup("Unsaved file changes");
    if(ImGui::BeginPopupModal("Unsaved file changes",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Save local changes before continuing?");
        if(ImGui::Button("Save file")) { fileSave(); if(!cal.dirty) { performPending(); ImGui::CloseCurrentPopup(); } }
        ImGui::SameLine(); if(ImGui::Button("Discard")) { performPending(); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine(); if(ImGui::Button("Cancel")) { pendingAction=PendingAction::None; ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
    if(confirmSave) { ImGui::OpenPopup("Save active tune"); confirmSave=false; }
    if(ImGui::BeginPopupModal("Save active tune",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Save the ECU's active tune to flash? Engine must be stopped.");
        ImGui::TextUnformatted("Outputs remain off until a key cycle after saving.");
        ImGui::TextUnformatted("Local edits must be written to the active tune first.");
        bool differs=cal.loaded && (!ecuSynced || memcmp(cal.data,ecuData,CAL_SIZE));
        ImGui::BeginDisabled(differs);
        if(ImGui::Button("Save tune to ECU flash")) { ecuSave(); ImGui::CloseCurrentPopup(); }
        ImGui::EndDisabled();
        if(differs) ImGui::TextUnformatted("Read or write the active tune before saving.");
        ImGui::SameLine(); if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if(confirmFirmwareFlash) { ImGui::OpenPopup("Update firmware"); confirmFirmwareFlash=false; }
    if(ImGui::BeginPopupModal("Update firmware",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Image: %zu bytes; %d flash sectors will be erased",pendingFirmwareInfo.size,pendingFirmwareInfo.sectorsToErase);
        ImGui::TextUnformatted("Both stored tunes will be erased. Restore a saved tune if this image contains no calibration.");
        if(ImGui::Button("Program firmware")) {
            beginFlash();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine(); if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup(); ImGui::EndPopup();
    }
    if(showReviewIssues) {
        if(ImGui::Begin("Calibration review",&showReviewIssues)) {
            auto issues=ValidateCalibration(cal);
            if(issues.empty()) ImGui::TextUnformatted("All firmware validation rules pass.");
            for(const auto& issue:issues) { ImGui::TextWrapped("%s",issue.message.c_str()); if(!issue.allowed.empty()) ImGui::TextWrapped("%s",issue.allowed.c_str()); }
            ImGui::TextUnformatted("Structural ranges require a stopped engine:");
            for(int i=0;i<NUM_STRUCTURAL_RANGES;++i) ImGui::Text("0x%03X - 0x%03X",STRUCTURAL_RANGES[i].start,STRUCTURAL_RANGES[i].end-1);
        }
        ImGui::End();
    }
    if(showAbout) {
        if(ImGui::Begin("About Tuning Wizard",&showAbout)) { ImGui::TextUnformatted("Tuning Wizard"); ImGui::Text("Version %s",TW_VERSION); ImGui::TextUnformatted("Standalone ECU calibration and logging"); }
        ImGui::End();
    }
    DrawHelpBook(help);
    if(!busy && !ImGui::GetIO().WantTextInput && ImGui::GetIO().KeyCtrl) {
        if(ImGui::IsKeyPressed(ImGuiKey_O,false)) guardedOpen();
        if(ImGui::IsKeyPressed(ImGuiKey_S,false) && cal.loaded) fileSave();
        if(ImGui::IsKeyPressed(ImGuiKey_W,false) && serial.isOpen() && cal.loaded) ecuWrite();
    }
    std::string title=cal.filePath[0]?cal.filePath:"Tuning Wizard";
    if(cal.filePath[0]) title+=" - Tuning Wizard";
    if(cal.dirty) title+=" *";
    SetWindowTextA(hwnd,title.c_str());
}
AutoTuneContext App::autotuneContext() const {
    const bool matches=cal.loaded && ecuSynced && !memcmp(cal.data,ecuData,CAL_SIZE);
    return AutoTuneContext::FromCalibration(ecuSynced?ecuData:cal.loaded?cal.data:nullptr,matches);
}
void App::syncAutotune() {
    const std::string key=cal.loaded ? (cal.filePath[0] ? std::string(cal.filePath) : std::string("<read from ECU>")) : std::string();
    if(key!=autotuneLockKey) { autotuneLockKey=key; loadAutotuneLocks(); }
    if(!autotune.settings.sameErrorModel(autotuneSettingsSeen)) autotune.clear();
    autotuneSettingsSeen=autotune.settings;
    if(!cal.loaded || !ecuSynced) {
        // Generation mismatch, failed transfer or a different file: nothing is known.
        if(autotuneReferenceValid) { autotune.clear(); autotuneReferenceValid=false; }
        return;
    }
    if(!autotuneReferenceValid) { autotune.clear(); memcpy(autotuneReference,ecuData,CAL_SIZE); autotuneReferenceValid=true; }
    else if(memcmp(autotuneReference,ecuData,CAL_SIZE)) {
        if(memcmp(autotuneReference+256,ecuData+256,CAL_SIZE-256)) autotune.clear();
        else autotune.resetCells(autotuneReference,ecuData);
        memcpy(autotuneReference,ecuData,CAL_SIZE);
    }
    // Unsent local VE edits: those cells' statistics describe a different VE.
    if(memcmp(cal.data,ecuData,256)) autotune.resetCells(ecuData,cal.data);
    if(!autotune.baselineValid) autotune.setBaseline(ecuData);
}
int App::applyAutotuneProposals(bool automatic) {
    if(!cal.loaded) return 0;
    CalBuffer proposed; const int changed=autotune.propose(cal,proposed);
    if(!changed) return 0;
    unsigned char before[256]; memcpy(before,cal.data,256);
    undo.record(cal.data,0,256,automatic?"Autotune auto-apply":"Autotune VE proposal");
    memcpy(cal.data,proposed.data,256); cal.recomputeDirty(); undo.finalize(cal.data,0,256);
    autotune.resetCells(before,cal.data);
    return changed;
}
void App::analyseAutotuneLog() {
    if(!cal.loaded) return;
    char path[260]={};
    OPENFILENAMEA ofn={}; ofn.lStructSize=sizeof(ofn); ofn.hwndOwner=hwnd;
    ofn.lpstrFilter="CSV logs (*.csv)\0*.csv\0All Files (*.*)\0*.*\0"; ofn.lpstrFile=path; ofn.nMaxFile=sizeof(path);
    ofn.Flags=OFN_FILEMUSTEXIST;
    if(!GetOpenFileNameA(&ofn)) return;
    std::vector<AutoTuneLogFrame> frames;
    if(!LoadAutotuneLog(path,frames,autotuneLog)) { snprintf(statusLine,sizeof(statusLine),"Log analysis: %s",autotuneLog.error.c_str()); return; }
    // Offline analysis replaces live statistics and runs against the loaded calibration.
    autotune.collecting=false; autotune.settings.autoApply=false; autotune.clear();
    if(!autotune.baselineValid) autotune.setBaseline(cal.data);
    ReplayAutotuneLog(autotune,frames,AutoTuneContext::FromCalibration(cal.data,true),cal.data,autotuneLog);
    snprintf(statusLine,sizeof(statusLine),"Analysed %zu log rows: %u samples accepted",frames.size(),autotune.accepted);
}
static std::string AutotuneFilePath(const char* name) {
    std::string dir;
    return GetWizardDataDirectory(dir) ? dir+"\\"+name : std::string(name);
}
static bool WriteTextAtomically(const std::string& finalPath,const std::string& text) {
    const std::string temp=finalPath+".tmp";
    FILE* f=fopen(temp.c_str(),"wb"); if(!f) return false;
    const bool ok=fwrite(text.data(),1,text.size(),f)==text.size() && fflush(f)==0;
    if(fclose(f)!=0 || !ok || !MoveFileExA(temp.c_str(),finalPath.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
        DeleteFileA(temp.c_str()); return false;
    }
    return true;
}
static std::string ReadText(const std::string& path) {
    std::string text; FILE* f=fopen(path.c_str(),"rb"); if(!f) return text;
    char buffer[4096]; size_t n;
    while((n=fread(buffer,1,sizeof(buffer),f))>0) text.append(buffer,n);
    fclose(f); return text;
}
static std::vector<std::string> Lines(const std::string& text) {
    std::vector<std::string> lines; size_t start=0;
    while(start<text.size()) {
        size_t end=text.find('\n',start); if(end==std::string::npos) end=text.size();
        std::string line=text.substr(start,end-start); start=end+1;
        if(!line.empty() && line.back()=='\r') line.pop_back();
        lines.push_back(line);
    }
    return lines;
}
void App::loadAutotuneSettings() {
    autotune.settings.parse(ReadText(AutotuneFilePath("tw_autotune.txt")));
    autotuneSettingsSeen=autotune.settings; autotuneSavedSettings=autotune.settings.serialize();
}
void App::loadDeveloperMode() {
    developerMode=ReadText(AutotuneFilePath("tw_developer.txt")).rfind("1",0)==0;
}
void App::saveDeveloperMode() {
    WriteTextAtomically(AutotuneFilePath("tw_developer.txt"),developerMode?"1\n":"0\n");
}
// One bounded exchange with the monitor paused, as for a firmware check.
void App::readTimingHealth(bool clearMaxima) {
    if(ecuBusy() || !serial.isOpen()) return;
    if(!ecu.stopMonitor()) { snprintf(statusLine,sizeof(statusLine),"Could not pause monitoring for the timing health read"); return; }
    ecu.clearMonitorUpdates();
    TimingHealth health;
    if(ecu.timingHealth(health,clearMaxima)) {
        timingHealth=health; timingHealthValid=true; timingHealthAt=GetTickCount64();
        snprintf(statusLine,sizeof(statusLine),clearMaxima?"Timing health read; maxima reset":"Timing health read");
    } else snprintf(statusLine,sizeof(statusLine),"Timing health unavailable: the ECU did not answer command 2F 03/02");
    if(!updateOnly) ecu.startMonitor();
}
bool App::readKnockDetail(bool withJob,bool quiet) {
    if(ecuBusy() || !serial.isOpen()) return false;
    if(!ecu.stopMonitor()) { snprintf(statusLine,sizeof(statusLine),"Could not pause monitoring for the knock read"); return false; }
    ecu.clearMonitorUpdates();
    KnockDetail detail;
    const bool ok=ecu.knockDetail(detail,withJob);
    if(ok) {
        knockDetail=detail; knockDetailValid=true; knockDetailAt=GetTickCount64();
        if(detail.fault) { knockFaultCapture=detail; knockFaultCaptured=true; knockFaultAt=knockDetailAt; }
        if(!quiet) snprintf(statusLine,sizeof(statusLine),"Knock detail read");
    } else snprintf(statusLine,sizeof(statusLine),"Knock detail unavailable: the ECU did not answer command %s",withJob?"35 03":"34");
    if(!updateOnly) ecu.startMonitor();
    return ok;
}
// Bench jobs run with the engine stopped and enter the ECU's service session;
// the session ends by itself once the job has finished and the engine is stopped.
void App::knockBenchJob(uint8_t action) {
    if(ecuBusy() || !serial.isOpen()) return;
    if(!ecu.stopMonitor()) { snprintf(statusLine,sizeof(statusLine),"Could not pause monitoring for the knock bench job"); return; }
    ecu.clearMonitorUpdates();
    const bool ok=ecu.knockJob(action);
    KnockDetail detail;
    if(ecu.knockDetail(detail,true)) { knockDetail=detail; knockDetailValid=true; knockDetailAt=GetTickCount64(); }
    if(!updateOnly) ecu.startMonitor();
    knockJobPolling=ok && action!=0;
    knockJobNextPoll=GetTickCount64()+500;
    if(action==0) snprintf(statusLine,sizeof(statusLine),ok?"Knock bench job stopped":"The ECU refused to stop the knock bench job");
    else if(ok) snprintf(statusLine,sizeof(statusLine),action==2?"Knock self-test started":"Knock bench sampling started");
    else snprintf(statusLine,sizeof(statusLine),"The ECU refused the knock bench job: it needs key on, engine stopped and not turning, "
                  "a valid tune, no save in progress and no other tool session");
}
void App::saveAutotuneSettings() {
    const std::string text=autotune.settings.serialize();
    if(text!=autotuneSavedSettings && WriteTextAtomically(AutotuneFilePath("tw_autotune.txt"),text)) autotuneSavedSettings=text;
}
// Locks are wizard state, never in the ECU image: one line per calibration,
// 64 hex digits (cell 0 first, most significant bit first), a tab, then the key.
void App::loadAutotuneLocks() {
    autotune.locks={};
    if(autotuneLockKey.empty()) return;
    for(const auto& line:Lines(ReadText(AutotuneFilePath("tw_autotune_locks.txt")))) {
        if(line.size()<66 || line[64]!='\t' || line.substr(65)!=autotuneLockKey) continue;
        for(int i=0;i<64;++i) {
            const char c=line[i]; const int v=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:0;
            for(int b=0;b<4;++b) autotune.locks[i*4+b]=((v>>(3-b))&1)!=0;
        }
    }
}
void App::saveAutotuneLocks() {
    if(autotuneLockKey.empty()) return;
    const std::string path=AutotuneFilePath("tw_autotune_locks.txt");
    std::string out;
    for(const auto& line:Lines(ReadText(path))) if(line.size()>=66 && line.substr(65)!=autotuneLockKey) out+=line+"\n";
    bool any=false; std::string bits;
    for(int i=0;i<64;++i) {
        int v=0; for(int b=0;b<4;++b) v=(v<<1)|(autotune.locks[i*4+b]?1:0);
        any|=v!=0; bits+="0123456789abcdef"[v];
    }
    if(any) out+=bits+"\t"+autotuneLockKey+"\n";
    WriteTextAtomically(path,out);
}
