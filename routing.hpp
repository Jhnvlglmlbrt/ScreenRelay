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

// Check the parent chain without mistaking a PID for its own ancestor.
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

// Accept exactly one image basename, with an optional .exe. Never treat a
// missing or invalid selection as permission to capture every application.
inline Name gameName(const Name& input) {
    const auto first=input.find_first_not_of(L" \t");
    if (first==Name::npos) return {};
    const auto length=input.find_last_not_of(L" \t")-first+1;
    if (length>255) return {};
    Name stem=lower(input.substr(first,length));
    if (stem.size()>=4 && stem.compare(stem.size()-4,4,L".exe")==0) stem.resize(stem.size()-4);
    else if (stem.find(L'.')!=Name::npos) return {}; // e.g. game.dll
    if (stem.empty() || stem.size()>251 || stem.front()==L'.' || stem.back()==L'.' ||
        stem.back()==L' ' || stem.find(L".exe")!=Name::npos ||
        stem.find_first_of(L"\\/:*?\"<>|,;")!=Name::npos) return {};
    bool hasName=false;
    for (auto c:stem) {
        if (c<32 || c==127) return {};
        if (std::iswalnum(c) || c>127) hasName=true;
    }
    if (!hasName) return {};
    static const std::set<Name> denied={
        L"unknown", L"none", L"null", L"неизвестно", L"system", L"idle",
        L"con", L"aux", L"prn", L"nul",
        L"chrome", L"chromium", L"chrome_proxy", L"chromewebview", L"firefox",
        L"edge", L"msedge", L"msedgewebview2", L"microsoftedge", L"microsoftedgecp", L"iexplore",
        L"brave", L"opera", L"operagx", L"opera_gx", L"vivaldi", L"browser",
        L"yandex", L"yandexbrowser", L"librewolf", L"waterfox", L"floorp", L"zen",
        L"arc", L"comet", L"thorium", L"palemoon", L"seamonkey", L"duckduckgo",
        L"safari", L"maxthon", L"tor", L"steamwebhelper", L"epicwebhelper"
    };
    if (denied.count(stem)) return {};
    if (stem.size()==4 && (stem.compare(0,3,L"lpt")==0 || stem.compare(0,3,L"com")==0) &&
        stem[3]>=L'1' && stem[3]<=L'9') return {};
    auto image=stem+L".exe";
    return protectedProcess(image)?Name{}:image;
}

inline Plan routeGame(const Snapshot& s, const std::vector<Window>& windows, Pid self,
                      const Name& gameExe) {
    if (!s.ok) return {};
    const Name game=gameName(gameExe);
    if (game.empty()) return {};
    const Plan ambiguous{{},{},{game}};
    std::set<Pid> matching, relevant, audible;
    for (const auto& pair:s.procs) {
        const auto& name=pair.second.name;
        if (pair.first>4 && name.size()==game.size() && lower(name)==game) matching.insert(pair.first);
    }
    bool elsewhere=false;
    for (const auto& w:windows) {
        if (!matching.count(w.pid)) continue;
        if (w.location==Location::target) relevant.insert(w.pid);
        else elsewhere=true;
    }
    if (relevant.empty()) return {};
    if (elsewhere) return ambiguous;
    for (Pid p:s.playing) {
        if (!matching.count(p)) continue;
        audible.insert(p);
        relevant.insert(p);
    }
    // Two copies started by the same launcher are still separate games.
    // Only an uninterrupted chain of matching images can join a family.
    Pid family=0;
    for (Pid p:relevant) {
        if (p==self || below(s,p,p) || below(s,p,self)) return ambiguous;
        Pid root=p;
        while (matching.count(s.procs.at(root).parent)) root=s.procs.at(root).parent;
        if (family && family!=root) return ambiguous;
        family=root;
    }
    if (audible.empty()) return {};
    Plan out;
    for (Pid p:audible) {
        // A parent loopback already contains all its children.
        if (std::any_of(audible.begin(),audible.end(),[&](Pid q){
            return q!=p && below(s,p,q);
        })) continue;
        if (below(s,self,p)) return ambiguous;
        // Reject even silent foreign children: they could start producing
        // audio before the next snapshot. An unrelated sibling is harmless.
        for (const auto& pair:s.procs) {
            Pid parent=pair.second.parent;
            if (!matching.count(pair.first) && matching.count(parent) &&
                (parent==p || below(s,parent,p))) return ambiguous;
        }
        out.roots.push_back(p);
    }
    if (!out.roots.empty()) out.selected.insert(game);
    return out;
}

// Only for the browser instance tied to our own TV data directory.
// A .exe filename, audio session or window title alone must never opt in.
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
