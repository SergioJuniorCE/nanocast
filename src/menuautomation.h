// UI Automation fallback for menu bars that are not classic HMENU menus (WinForms, WPF).
// AGPL-3.0, as Tinycast. Runs on a worker thread and releases every COM object before returning.
#pragma once
#include <windows.h>
#include <UIAutomation.h>
#include <oleauto.h>
#include <string>
#include <vector>
#include "menusearch.h"
#pragma comment(lib, "ole32")
#pragma comment(lib, "oleaut32")
#pragma comment(lib, "uiautomationcore")

namespace menuautomation {

constexpr DWORD kWalkBudgetMs = 1000;
constexpr DWORD kInvokeBudgetMs = 2000;
constexpr size_t kMaxNodes = 4000;

namespace detail {

template <class T>
inline void release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

inline std::wstring bstrText(BSTR b) {
    std::wstring text;
    if (b) {
        text.assign(b, SysStringLen(b));
        SysFreeString(b);
    }
    return text;
}

inline std::wstring nameOf(IUIAutomationElement* element) {
    BSTR b = nullptr;
    if (FAILED(element->get_CurrentName(&b))) return L"";
    return bstrText(b);
}

inline std::wstring acceleratorOf(IUIAutomationElement* element) {
    BSTR b = nullptr;
    if (FAILED(element->get_CurrentAcceleratorKey(&b))) return L"";
    return bstrText(b);
}

inline CONTROLTYPEID typeOf(IUIAutomationElement* element) {
    CONTROLTYPEID type = 0;
    if (FAILED(element->get_CurrentControlType(&type))) return 0;
    return type;
}

inline bool boolOf(IUIAutomationElement* element, HRESULT (STDMETHODCALLTYPE IUIAutomationElement::*getter)(BOOL*),
                   bool fallback) {
    BOOL value = FALSE;
    if (FAILED((element->*getter)(&value))) return fallback;
    return value != FALSE;
}

inline IUIAutomation* createAutomation() {
    IUIAutomation* uia = nullptr;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia)))) {
        uia = nullptr;
        if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia))))
            return nullptr;
    }
    // A hung target must not stall the walk longer than the budget.
    IUIAutomation2* timed = nullptr;
    if (SUCCEEDED(uia->QueryInterface(IID_PPV_ARGS(&timed))) && timed) {
        timed->put_ConnectionTimeout(200);
        timed->put_TransactionTimeout(200);
        timed->Release();
    }
    return uia;
}

inline IUIAutomationElement* findMenuBar(IUIAutomation* uia, IUIAutomationElement* root) {
    VARIANT value;
    VariantInit(&value);
    value.vt = VT_I4;
    value.lVal = UIA_MenuBarControlTypeId;
    IUIAutomationCondition* condition = nullptr;
    if (FAILED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, value, &condition)) || !condition) return nullptr;
    IUIAutomationElement* bar = nullptr;
    root->FindFirst(TreeScope_Descendants, condition, &bar);
    condition->Release();
    return bar;
}

inline IUIAutomationElement* firstChild(IUIAutomationTreeWalker* walker, IUIAutomationElement* parent) {
    IUIAutomationElement* child = nullptr;
    if (FAILED(walker->GetFirstChildElement(parent, &child))) return nullptr;
    return child;
}

inline IUIAutomationElement* nextSibling(IUIAutomationTreeWalker* walker, IUIAutomationElement* element) {
    IUIAutomationElement* next = nullptr;
    if (FAILED(walker->GetNextSiblingElement(element, &next))) return nullptr;
    return next;
}

// Calls `visit` for each MenuItem under `parent`, looking through submenu Menu containers without adding a path
// segment. `visit` returns false to stop; elements are borrowed for the duration of the call.
template <class Visit>
inline bool forEachMenuChild(IUIAutomationTreeWalker* walker, IUIAutomationElement* parent, Visit& visit, int depth = 0) {
    if (depth > 4) return true;
    IUIAutomationElement* child = firstChild(walker, parent);
    while (child) {
        CONTROLTYPEID type = typeOf(child);
        bool keepGoing = true;
        if (type == UIA_MenuControlTypeId) {
            keepGoing = forEachMenuChild(walker, child, visit, depth + 1);
        } else if (type == UIA_MenuItemControlTypeId || type == UIA_SeparatorControlTypeId) {
            keepGoing = visit(child);
        }
        IUIAutomationElement* next = keepGoing ? nextSibling(walker, child) : nullptr;
        child->Release();
        if (!keepGoing) return false;
        child = next;
    }
    return true;
}

struct Walker {
    IUIAutomationTreeWalker* tree = nullptr;
    ULONGLONG deadline = 0;
    size_t nodes = 0;

    bool done() const { return GetTickCount64() >= deadline || nodes >= kMaxNodes; }
};

inline void readMenuItems(Walker& w, IUIAutomationElement* parent, int depth, std::vector<menusearch::Node>& out) {
    if (depth >= menusearch::kMaxDepth) return;
    auto visit = [&](IUIAutomationElement* element) -> bool {
        if (w.done()) return false;
        ++w.nodes;
        CONTROLTYPEID type = typeOf(element);
        menusearch::Node node;
        node.title = nameOf(element);
        node.shortcut = acceleratorOf(element);
        node.enabled = boolOf(element, &IUIAutomationElement::get_CurrentIsEnabled, true);
        node.hidden = boolOf(element, &IUIAutomationElement::get_CurrentIsOffscreen, false);
        node.separator = type == UIA_SeparatorControlTypeId;
        node.uia = true;
        node.canPress = node.enabled;

        IUIAutomationExpandCollapsePattern* expandable = nullptr;
        ExpandCollapseState state = ExpandCollapseState_LeafNode;
        bool hasChildrenRole = false;
        if (SUCCEEDED(element->GetCurrentPatternAs(UIA_ExpandCollapsePatternId, IID_PPV_ARGS(&expandable))) &&
            expandable) {
            if (SUCCEEDED(expandable->get_CurrentExpandCollapseState(&state)) &&
                state != ExpandCollapseState_LeafNode)
                hasChildrenRole = true;
        }
        node.hasSubmenu = hasChildrenRole;
        if (hasChildrenRole) {
            bool expandedByUs = false;
            if (state != ExpandCollapseState_Expanded && SUCCEEDED(expandable->Expand())) {
                expandedByUs = true;
                // Some providers populate the submenu just after Expand returns.
                IUIAutomationElement* probe = firstChild(w.tree, element);
                if (probe) {
                    probe->Release();
                } else {
                    for (int attempt = 0; attempt < 4 && !w.done(); ++attempt) {
                        Sleep(10);
                        probe = firstChild(w.tree, element);
                        if (probe) {
                            probe->Release();
                            break;
                        }
                    }
                }
            }
            readMenuItems(w, element, depth + 1, node.children);
            if (expandedByUs) expandable->Collapse();
        } else if (!node.separator) {
            IUIAutomationInvokePattern* invoke = nullptr;
            if (SUCCEEDED(element->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(&invoke))) && invoke) {
                node.canPress = true;
                invoke->Release();
            } else {
                node.canPress = false;
            }
        }
        if (expandable) expandable->Release();
        out.push_back(std::move(node));
        return !w.done();
    };
    forEachMenuChild(w.tree, parent, visit);
}

// Finds the element named `want` under `parent` and runs `visit` on it; true stops the search.
template <class Visit>
inline bool findNamedChild(IUIAutomationTreeWalker* walker, IUIAutomationElement* parent, const std::wstring& want,
                           Visit& visit, int depth = 0) {
    if (depth > 4) return false;
    bool found = false;
    auto check = [&](IUIAutomationElement* child) -> bool {
        if (nameOf(child) != want) return true;
        found = visit(child);
        return !found;
    };
    IUIAutomationElement* element = firstChild(walker, parent);
    while (element && !found) {
        CONTROLTYPEID type = typeOf(element);
        if (type == UIA_MenuControlTypeId) {
            found = findNamedChild(walker, element, want, visit, depth + 1);
        } else if (type == UIA_MenuItemControlTypeId) {
            found = !check(element);
        }
        if (found) break;
        IUIAutomationElement* next = nextSibling(walker, element);
        element->Release();
        element = next;
    }
    if (element) element->Release();
    return found;
}

inline bool invokeFrom(IUIAutomationTreeWalker* tree, IUIAutomationElement* parent, const std::wstring* path,
                       size_t count, size_t index, ULONGLONG deadline,
                       std::vector<IUIAutomationExpandCollapsePattern*>& expanded) {
    if (GetTickCount64() >= deadline) return false;
    bool last = index + 1 == count;
    auto visit = [&](IUIAutomationElement* child) -> bool {
        if (last) {
            if (!boolOf(child, &IUIAutomationElement::get_CurrentIsEnabled, true)) return false;
            IUIAutomationInvokePattern* invoke = nullptr;
            bool done = false;
            if (SUCCEEDED(child->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(&invoke))) && invoke) {
                done = SUCCEEDED(invoke->Invoke());
                invoke->Release();
            }
            return done;
        }
        IUIAutomationExpandCollapsePattern* ec = nullptr;
        if (FAILED(child->GetCurrentPatternAs(UIA_ExpandCollapsePatternId, IID_PPV_ARGS(&ec))) || !ec) return false;
        ExpandCollapseState state = ExpandCollapseState_LeafNode;
        if (FAILED(ec->get_CurrentExpandCollapseState(&state)) || state == ExpandCollapseState_LeafNode) {
            ec->Release();
            return false;
        }
        bool expandedByUs = false;
        if (state != ExpandCollapseState_Expanded) {
            if (FAILED(ec->Expand())) {
                ec->Release();
                return false;
            }
            expandedByUs = true;
            expanded.push_back(ec);
        } else {
            ec->Release();
        }
        if (invokeFrom(tree, child, path, count, index + 1, deadline, expanded)) return true;
        if (expandedByUs) {
            expanded.back()->Collapse();
            expanded.back()->Release();
            expanded.pop_back();
        }
        return false;
    };
    return findNamedChild(tree, parent, path[index], visit);
}

}  // namespace detail

// Walks the MenuBar > MenuItem tree of `hwnd`, expanding collapsed submenus as needed and collapsing them again.
// Returns false (with `hasMenuBar` false) when the app exposes no UIA menu bar. The calling thread must not own
// a COM apartment.
inline bool walkUia(HWND hwnd, std::vector<menusearch::Item>& out, bool* hasMenuBar = nullptr) {
    if (hasMenuBar) *hasMenuBar = false;
    out.clear();
    if (!hwnd || !IsWindow(hwnd)) return false;
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return false;
    bool ok = false;
    IUIAutomation* uia = detail::createAutomation();
    if (uia) {
        IUIAutomationElement* root = nullptr;
        if (SUCCEEDED(uia->ElementFromHandle(hwnd, &root)) && root) {
            IUIAutomationElement* bar = detail::findMenuBar(uia, root);
            if (bar) {
                if (hasMenuBar) *hasMenuBar = true;
                IUIAutomationTreeWalker* tree = nullptr;
                if (FAILED(uia->get_ControlViewWalker(&tree)) || !tree)
                    if (FAILED(uia->get_RawViewWalker(&tree))) tree = nullptr;
                if (tree) {
                    detail::Walker walker;
                    walker.tree = tree;
                    walker.deadline = GetTickCount64() + kWalkBudgetMs;
                    std::vector<menusearch::Node> roots;
                    detail::readMenuItems(walker, bar, 0, roots);
                    out = menusearch::collect(roots);
                    ok = true;
                    detail::release(tree);
                }
                detail::release(bar);
            }
            detail::release(root);
        }
        detail::release(uia);
    }
    CoFreeUnusedLibrariesEx(0, 0);
    CoUninitialize();
    return ok;
}

// Resolves a leaf by menu path again (after the app regained focus) and invokes it with InvokePattern.
// The calling thread must not own a COM apartment.
inline bool invokeUia(HWND hwnd, const std::vector<std::wstring>& parents, const std::wstring& title) {
    if (!hwnd || !IsWindow(hwnd) || title.empty()) return false;
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return false;
    bool ok = false;
    IUIAutomation* uia = detail::createAutomation();
    if (uia) {
        IUIAutomationElement* root = nullptr;
        if (SUCCEEDED(uia->ElementFromHandle(hwnd, &root)) && root) {
            IUIAutomationElement* bar = detail::findMenuBar(uia, root);
            if (bar) {
                IUIAutomationTreeWalker* tree = nullptr;
                if (FAILED(uia->get_ControlViewWalker(&tree)) || !tree)
                    if (FAILED(uia->get_RawViewWalker(&tree))) tree = nullptr;
                if (tree) {
                    std::vector<std::wstring> path = parents;
                    path.push_back(title);
                    std::vector<IUIAutomationExpandCollapsePattern*> expanded;
                    ok = detail::invokeFrom(tree, bar, path.data(), path.size(), 0,
                                            GetTickCount64() + kInvokeBudgetMs, expanded);
                    for (auto it = expanded.rbegin(); it != expanded.rend(); ++it) {
                        (*it)->Collapse();
                        (*it)->Release();
                    }
                    detail::release(tree);
                }
                detail::release(bar);
            }
            detail::release(root);
        }
        detail::release(uia);
    }
    CoFreeUnusedLibrariesEx(0, 0);
    CoUninitialize();
    return ok;
}

}  // namespace menuautomation
