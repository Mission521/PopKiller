#pragma once
#include "RuleTypes.h"
#include "Win7Resources.h"

namespace RuleEditor
{
    inline constexpr wchar_t const* FieldLabels[]{ L"进程名", L"完整路径", L"窗口标题", L"窗口类名" };
    inline constexpr wchar_t const* ModeLabels[]{ L"包含", L"精确", L"通配符", L"类名随机" };

    inline std::wstring Text(HWND control)
    {
        auto length = ::GetWindowTextLengthW(control);
        std::wstring value(static_cast<size_t>(length) + 1, L'\0');
        int copied = ::GetWindowTextW(control, value.data(), length + 1);
        value.resize(copied);
        return value;
    }

    inline std::wstring Describe(PopupBlocker::RuleCondition const& condition)
    {
        if (condition.mode == PopupBlocker::MatchMode::RandomClass) return ModeLabels[3];
        return std::wstring(FieldLabels[static_cast<int>(condition.field)]) + L" " +
            ModeLabels[static_cast<int>(condition.mode)] + L" " + condition.pattern;
    }

    inline std::wstring Describe(PopupBlocker::Rule const& rule)
    {
        std::wstring text;
        for (auto const& condition : rule.conditions)
        {
            if (!text.empty()) text += L" 且 ";
            text += Describe(condition);
        }
        return text;
    }

    inline void UpdateInput(HWND dialog)
    {
        bool random = ::SendDlgItemMessageW(dialog, IDC_RULE_MODE, CB_GETCURSEL, 0, 0) == 3;
        if (random) ::SendDlgItemMessageW(dialog, IDC_RULE_FIELD, CB_SETCURSEL, 3, 0);
        ::EnableWindow(::GetDlgItem(dialog, IDC_RULE_FIELD), !random);
        ::EnableWindow(::GetDlgItem(dialog, IDC_RULE_PATTERN), !random);
    }

    inline void LoadCondition(HWND dialog, PopupBlocker::Rule const& rule, int index)
    {
        auto condition = index >= 0 ? rule.conditions[index] : PopupBlocker::RuleCondition{};
        ::SendDlgItemMessageW(dialog, IDC_RULE_FIELD, CB_SETCURSEL, static_cast<int>(condition.field), 0);
        ::SendDlgItemMessageW(dialog, IDC_RULE_MODE, CB_SETCURSEL, static_cast<int>(condition.mode), 0);
        ::SetDlgItemTextW(dialog, IDC_RULE_PATTERN, condition.pattern.c_str());
        ::EnableWindow(::GetDlgItem(dialog, IDC_RULE_REMOVE), index >= 0);
        UpdateInput(dialog);
    }

    inline void Refresh(HWND dialog, PopupBlocker::Rule const& rule, int index)
    {
        HWND list = ::GetDlgItem(dialog, IDC_RULE_CONDITIONS);
        ::SendMessageW(list, LB_RESETCONTENT, 0, 0);
        for (auto const& condition : rule.conditions)
        {
            auto description = Describe(condition);
            ::SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(description.c_str()));
        }
        ::SendMessageW(list, LB_SETCURSEL, index, 0);
        LoadCondition(dialog, rule, index);
    }

    inline bool ReadCondition(HWND dialog, PopupBlocker::RuleCondition& condition)
    {
        using namespace PopupBlocker;
        condition.mode = static_cast<MatchMode>(::SendDlgItemMessageW(dialog, IDC_RULE_MODE, CB_GETCURSEL, 0, 0));
        condition.field = static_cast<RuleField>(::SendDlgItemMessageW(dialog, IDC_RULE_FIELD, CB_GETCURSEL, 0, 0));
        if (condition.mode == MatchMode::RandomClass) return true;
        condition.pattern = Lower(Text(::GetDlgItem(dialog, IDC_RULE_PATTERN)));
        if (!condition.pattern.empty()) return true;
        ::MessageBoxW(dialog, L"请输入匹配内容。", L"PopKiller", MB_OK | MB_ICONINFORMATION);
        ::SetFocus(::GetDlgItem(dialog, IDC_RULE_PATTERN));
        return false;
    }

    struct State
    {
        PopupBlocker::Rule rule;
        int selected = -1;
    };

    inline INT_PTR CALLBACK DialogProc(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam)
    {
        auto* state = reinterpret_cast<State*>(::GetWindowLongPtrW(dialog, DWLP_USER));
        if (message == WM_INITDIALOG)
        {
            state = reinterpret_cast<State*>(lparam);
            ::SetWindowLongPtrW(dialog, DWLP_USER, lparam);
            for (auto label : FieldLabels)
                ::SendDlgItemMessageW(dialog, IDC_RULE_FIELD, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
            for (auto label : ModeLabels)
                ::SendDlgItemMessageW(dialog, IDC_RULE_MODE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
            for (auto label : { L"黑名单 · 拦截", L"白名单 · 放行" })
                ::SendDlgItemMessageW(dialog, IDC_RULE_LIST_TYPE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));

            ::SendDlgItemMessageW(dialog, IDC_RULE_LIST_TYPE, CB_SETCURSEL, state->rule.isWhitelist ? 1 : 0, 0);
            ::SetDlgItemTextW(dialog, IDC_RULE_COMMENT, state->rule.comment.c_str());
            state->selected = state->rule.conditions.empty() ? -1 : 0;
            Refresh(dialog, state->rule, state->selected);
            return TRUE;
        }
        if (message != WM_COMMAND || !state) return FALSE;

        auto& conditions = state->rule.conditions;
        switch (LOWORD(wparam))
        {
        case IDC_RULE_MODE:
            if (HIWORD(wparam) == CBN_SELCHANGE) UpdateInput(dialog);
            return TRUE;
        case IDC_RULE_CONDITIONS:
            if (HIWORD(wparam) == LBN_SELCHANGE)
            {
                int previous = state->selected;
                int next = static_cast<int>(::SendDlgItemMessageW(dialog, IDC_RULE_CONDITIONS, LB_GETCURSEL, 0, 0));
                PopupBlocker::RuleCondition condition;
                if (previous >= 0 && !ReadCondition(dialog, condition))
                {
                    ::SendDlgItemMessageW(dialog, IDC_RULE_CONDITIONS, LB_SETCURSEL, previous, 0);
                    return TRUE;
                }
                if (previous >= 0) conditions[previous] = std::move(condition);
                state->selected = next;
                Refresh(dialog, state->rule, next);
            }
            return TRUE;
        case IDC_RULE_APPEND:
        {
            PopupBlocker::RuleCondition condition;
            if (ReadCondition(dialog, condition))
            {
                if (state->selected >= 0) conditions[state->selected] = std::move(condition);
                else conditions.push_back(std::move(condition));
                state->selected = -1;
                Refresh(dialog, state->rule, -1);
                ::SetFocus(::GetDlgItem(dialog, IDC_RULE_FIELD));
            }
            return TRUE;
        }
        case IDC_RULE_REMOVE:
            if (state->selected >= 0)
            {
                conditions.erase(conditions.begin() + state->selected);
                state->selected = conditions.empty() ? -1 :
                    (std::min)(state->selected, static_cast<int>(conditions.size()) - 1);
                Refresh(dialog, state->rule, state->selected);
            }
            return TRUE;
        case IDOK:
        {
            if (state->selected >= 0 || conditions.empty() ||
                ::GetWindowTextLengthW(::GetDlgItem(dialog, IDC_RULE_PATTERN)) != 0 ||
                ::SendDlgItemMessageW(dialog, IDC_RULE_MODE, CB_GETCURSEL, 0, 0) == 3)
            {
                PopupBlocker::RuleCondition condition;
                if (!ReadCondition(dialog, condition)) return TRUE;
                if (state->selected >= 0) conditions[state->selected] = std::move(condition);
                else conditions.push_back(std::move(condition));
            }
            state->rule.isWhitelist = ::SendDlgItemMessageW(dialog, IDC_RULE_LIST_TYPE, CB_GETCURSEL, 0, 0) == 1;
            state->rule.comment = Text(::GetDlgItem(dialog, IDC_RULE_COMMENT));
            ::EndDialog(dialog, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            ::EndDialog(dialog, IDCANCEL);
            return TRUE;
        default:
            return FALSE;
        }
    }

    inline bool Edit(HWND owner, PopupBlocker::Rule& rule)
    {
        State state{ rule };
        if (::DialogBoxParamW(::GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_RULE_EDITOR),
            owner, DialogProc, reinterpret_cast<LPARAM>(&state)) != IDOK)
        {
            return false;
        }
        rule = std::move(state.rule);
        return true;
    }
}
