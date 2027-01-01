#pragma once
#include <map>
#include <set>
#include <vector>
#include <string>
#include <cwctype>
#include <algorithm>
#include <cstdint>

namespace relay {
using Pid = std::uint32_t;
using Name = std::wstring;
struct Process { Pid parent; Name name; };
struct Snapshot {
    std::map<Pid,Process> procs;
    std::set<Pid> playing;
    bool ok = false;
};
enum class Location { target, offscreen, elsewhere };
struct Window { Pid pid; Location location; };
struct Plan {
    std::vector<Pid> roots;
    std::set<Name> selected, mixed;
    bool operator==(const Plan& p) const {
        return roots == p.roots && selected == p.selected && mixed == p.mixed;
    }
};
inline Name lower(Name s) {
    for (auto& ch : s) ch = static_cast<wchar_t>(std::towlower(ch));
    return s;
}
inline bool protectedProcess(const Name& n) {
    static const std::set<Name> omit = {
        L"explorer.exe", L"dwm.exe", L"applicationframehost.exe",
        L"shellexperiencehost.exe", L"startmenuexperiencehost.exe",
        L"searchhost.exe", L"searchapp.exe", L"systemsettings.exe",
        L"runtimebroker.exe", L"svchost.exe", L"sihost.exe",
        L"audiodg.exe", L"textinputhost.exe", L"taskmgr.exe",
        L"screenrelay.exe", L"vesktop.exe", L"webcord.exe", L"legcord.exe"
    };
    return n.empty() || !n.compare(0,7,L"discord") || omit.count(n);
}
// An audio session may be owned by a browser's child. Associate it only
// with an actual window from its own process tree, never by title.
inline Plan route(const Snapshot& s, const std::vector<Window>& windows, Pid self,
                  const std::set<Name>& blocked = {}) {
    Plan out;
    if (!s.ok) return out;
    std::set<Pid> visible;
    std::set<Name> here, away;
    for (const auto& w : windows) {
        auto it=s.procs.find(w.pid);
        if (it==s.procs.end() || w.pid==self) continue;
        const Name& n=it->second.name;
        if (w.location==Location::target) {
            here.insert(n);
            visible.insert(w.pid);
        } else away.insert(n);
    }
    for (auto& n : here)
        if (away.count(n) && !protectedProcess(n)) out.mixed.insert(n);
    std::map<Pid,Name> approved;
    for (Pid p : s.playing) {
        auto it=s.procs.find(p);
        if (p<=4 || p==self || it==s.procs.end()) continue;
        auto& n=it->second.name;
        if (protectedProcess(n) || blocked.count(n) || !here.count(n) || away.count(n)) continue;
        Pid root=p;
        for (int j=0; j<32 && root; ++j) {
            auto a=s.procs.find(root);
            if (a==s.procs.end() || a->second.name!=n || root==self) break;
            if (visible.count(root)) { approved.emplace(p,n); break; }
            root=a->second.parent;
        }
    }
    // Process loopback includes children. Never select a parent that also
    // owns an unrelated audible child (e.g. launcher -> game), or our renderer.
    std::set<Pid> unsafe;
    auto mark = [&](Pid p, bool deny) {
        Pid r=p;
        for (int j=0; j<64 && r; ++j) {
            auto a=s.procs.find(r);
            if (a==s.procs.end() || r==a->second.parent) break;
            r=a->second.parent;
            if (approved.count(r) && (deny || approved.at(r)!=approved.at(p)))
                unsafe.insert(r);
        }
    };
    for (Pid p : s.playing) mark(p,!approved.count(p));
    if (self) mark(self,true);
    for (auto& a : s.procs)
        if (protectedProcess(a.second.name) || blocked.count(a.second.name)) mark(a.first,true);
    for (auto& w : windows)
        if (s.procs.count(w.pid)) {
            auto n=s.procs.at(w.pid).name;
            Pid p=w.pid;
            for (int j=0; j<64 && p && s.procs.count(p); ++j) {
                auto parent=s.procs.at(p).parent;
                if (p==parent) break;
                p=parent;
                if (approved.count(p) && approved.at(p)!=n) unsafe.insert(p);
            }
        }
    for (Pid p:unsafe) approved.erase(p);
    for (auto& a : approved) {
        Pid r=a.first;
        bool nested=false;
        for (int j=0; j<64 && r; ++j) {
            auto t=s.procs.find(r);
            if (t==s.procs.end() || r==t->second.parent) break;
            r=t->second.parent;
            if (approved.count(r)) {nested=true; break;}
        }
        if (!nested) {out.roots.push_back(a.first); out.selected.insert(a.second);}
    }
    return out;
}

// Only for the browser instance tied to our own TV data directory.
// A .exe filename, audio session or window title alone must never opt in.
inline bool below(const Snapshot& s, Pid child, Pid parent) {
    if (!parent || !child) return false;
    for (unsigned hop=0; hop<64; ++hop) {
        auto i=s.procs.find(child);
        if (i==s.procs.end() || !i->second.parent) return false;
        child=i->second.parent;
        if (child==parent) return true;
    }
    return true; // invalid ancestry, prefer dropping a source
}
inline Plan routeTV(const Snapshot& s, const std::vector<Window>& windows, Pid self,
                    const std::set<Name>& blocked, Pid tvRoot) {
    Plan out;
    auto tv=s.procs.find(tvRoot);
    if (!s.ok || tvRoot<=4 || tvRoot==self || tv==s.procs.end() ||
        tv->second.name!=L"chrome.exe" || blocked.count(L"chrome.exe") ||
        below(s,tvRoot,self) || below(s,self,tvRoot) || below(s,tvRoot,tvRoot)) return out;
    bool on=false, off=false;
    for (auto& w : windows) {
        if(w.pid==tvRoot) {
            if(w.location==Location::target) on=true;
            else off=true;
        } else if (below(s,w.pid,tvRoot)) {
            auto child=s.procs.find(w.pid);
            if(child==s.procs.end() || child->second.name!=L"chrome.exe" ||
               w.location!=Location::target) return out;
        }
    }
    if (!on || off) {
        if (on && off) out.mixed.insert(L"TV Chrome");
        return out;
    }
    // A non-Chrome application started by the TV browser can be a
    // descendant, which would otherwise be included by process loopback.
    for (const auto& pair:s.procs) {
        if (pair.second.name==L"chrome.exe") continue;
        if ((s.playing.count(pair.first) || protectedProcess(pair.second.name)
                || blocked.count(pair.second.name)) && below(s,pair.first,tvRoot)) return out;
    }
    out.roots.push_back(tvRoot);
    out.selected.insert(L"TV Chrome");
    return out;
}
}
