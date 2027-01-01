    {
        error = "open";
        return {};
    }
    WinHttpSetTimeouts(session, 4000, 4000, 8000, 8000);
    HINTERNET connect = WinHttpConnect(session, L"api.vk.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET request = connect
        ? WinHttpOpenRequest(connect, L"POST", L"/method/messages.send", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
        : nullptr;
    std::string response;
    if (request)
    {
        const wchar_t* headers = L"Content-Type: application/x-www-form-urlencoded\r\n";
        const BOOL sent = WinHttpSendRequest(
            request,
            headers,
            static_cast<DWORD>(-1),
            const_cast<char*>(body.data()),
            static_cast<DWORD>(body.size()),
            static_cast<DWORD>(body.size()),
            0);
        if (sent && WinHttpReceiveResponse(request, nullptr))
        {
            char buffer[1024];
            DWORD read = 0;
            while (WinHttpReadData(request, buffer, sizeof(buffer), &read) && read > 0)
            {
                response.append(buffer, buffer + read);
                if (response.size() > 4000)
                    break;
                read = 0;
            }
        }
        WinHttpCloseHandle(request);
    }
    if (connect)
        WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);

    if (response.find("\"error\"") != std::string::npos)
    {
        const std::string marker = "\"error_msg\":\"";
        const std::size_t at = response.find(marker);
        if (at != std::string::npos)
        {
            const std::size_t start = at + marker.size();
            const std::size_t end = response.find('"', start);
            error = end == std::string::npos ? response.substr(start) : response.substr(start, end - start);
        }
        else
            error = response;
        return {};
    }
    if (response.find("\"response\"") == std::string::npos)
    {
        error = response.empty() ? "no answer" : response;
        return {};
    }
    return response;
}

void send_vk_async(const std::string& message, const char* stampKey)
{
    if (g_vkBusy.exchange(true))
        return;
    const std::string token = g_vkToken;
    const std::string peer = g_vkPeer;
    const std::string key = stampKey ? stampKey : "";
    std::thread([message, token, peer, key]() {
        std::string error;
        const std::string response = vk_exchange(token, peer, message, error);
        std::string note;
        if (!response.empty())
        {
            note = "sent";
            if (!key.empty())
                touch_notify(key.c_str());
        }
        else if (error == "empty")
            note = "empty";
        else if (error == "peer")
            note = "peer";
        else
            note = error.empty() ? "fail" : error;
        {
            std::lock_guard<std::mutex> lock(g_vkMu);
            g_vkResult = note;
        }
        g_vkBusy.store(false);
    }).detach();
}

std::string renew_message(const std::string& name, int days, long long until)
{
    const char* term = until > 0 ? LarphopProfile::Date(until).c_str() : "none";
    char buffer[320];
    std::snprintf(
        buffer,
        sizeof(buffer),
        "larphop\n%s asks to extend access by %d days.\nCurrent term: %s.",
        name.c_str(),
        days,
        term);
    if (g_Language == Language::RU)
    {
        std::snprintf(
            buffer,
            sizeof(buffer),
            "larphop\n%s просит продлить доступ на %d дн.\nСрок сейчас: %s.",
            name.c_str(),
            days,
            until > 0 ? LarphopProfile::Date(until).c_str() : "не задан");
    }
    return buffer;
}

void ask_renew(const LarphopProfile::Session& session, int days)
{
    g_plan = days;
    const std::string name = session.name.empty() ? std::string("larphop") : session.name;
    const std::string message = renew_message(name, days, session.until);
    ImGui::SetClipboardText(message.c_str());
    load_vk();
    send_vk_async(message, "renew");
}

const char* kNewsId = "2026-12-21";

bool news_unseen()
{
    std::ifstream in(LarphopProfile::Dir() + "\\news_seen.txt");
    std::string seen;
    std::getline(in, seen);
    return seen != kNewsId;
}

void mark_news()
{
    CreateDirectoryA(LarphopProfile::Dir().c_str(), nullptr);
    std::ofstream out(LarphopProfile::Dir() + "\\news_seen.txt", std::ios::trunc);
    if (out)
        out << kNewsId;
}

void draw_renew(const LarphopProfile::Session& session)
{
    const int days = LarphopProfile::DaysLeft(session, LarphopProfile::Now());
    const bool urgent = days >= 0 && days <= 7;
    push_font(g_bold);
    if (days < 0)
        ImGui::TextUnformatted(Tr("Доступ без даты", "Access has no date"));
    else if (days == 0)
        ImGui::TextUnformatted(Tr("Срок закончился", "The term has ended"));
    else
        ImGui::Text(Tr("Осталось %d дн.", "%d days left"), days);
    pop_font(g_bold);
    ImGui::TextWrapped("%s", urgent
        ? Tr("Продление на 30 дней — один шаг. Заявка уходит в VK, текст ещё и копируется.", "30 days is one step. The request goes to VK, and the text is copied too.")
        : Tr("30 дней уже выбраны. 7 и 90 — если нужен другой срок.", "30 days is already selected. 7 and 90 are there if you want another term."));

    const char* primary = days == 0
        ? Tr("Вернуть доступ на 30 дней", "Restore 30 days")
        : Tr("Продлить на 30 дней", "Extend by 30 days");
    if (solid_button(primary, ImVec2(std::max(1.0f, ImGui::GetContentRegionAvail().x), urgent ? 40.0f : 36.0f), !g_vkBusy.load()))
        ask_renew(session, 30);

    if (ImGui::SmallButton(Tr("7 дней", "7 days")) && !g_vkBusy.load())
        ask_renew(session, 7);
    ImGui::SameLine();
    if (ImGui::SmallButton(Tr("90 дней", "90 days")) && !g_vkBusy.load())
        ask_renew(session, 90);

    std::string note;
    {
        std::lock_guard<std::mutex> lock(g_vkMu);
        note = g_vkResult;
    }
    if (g_vkBusy.load())
        ImGui::TextDisabled("%s", Tr("Отправляем в VK…", "Sending to VK..."));
    else if (note == "sent")
        ImGui::TextDisabled("%s", Tr("Заявка ушла в VK. Текст также в буфере.", "The request reached VK. The text is on the clipboard too."));
    else if (note == "empty")
        ImGui::TextDisabled("%s", Tr("Текст в буфере. Токен VK ещё не задан — вставь его на вкладке Update.", "The text is on the clipboard. The VK token is not set yet — add it on Update."));
    else if (note == "peer")
        ImGui::TextDisabled("%s", Tr("peer_id должен быть числом.", "peer_id has to be a number."));
    else if (!note.empty())
        ImGui::TextWrapped("%s", note.c_str());
}

void page_title(const char* title, const char* subtitle);

void draw_update()
{
    load_vk();
    if (news_unseen())
        mark_news();

    page_title("Update", Tr("Что изменилось в этой сборке.", "What changed in this build."));

    struct Note
    {
        const char* ru;
        const char* en;
    };
    const Note notes[] = {
        {"Агенты открываются только для выбранной стороны.", "Agents open only for the selected side."},
        {"Время в прыжке считается в воздухе, а не по пройденным юнитам.", "Air time counts time off the ground, not units walked."},
        {"Плеер умеет повтор: выключен, весь список, один трек.", "The player can repeat: off, the whole list, one track."},
        {"Код комплекта копирует оба набора и вставляется у другого человека.", "A look code copies both sets and pastes for someone else."},
    };
    for (const Note& note : notes)
    {
        ImGui::TextWrapped("·  %s", Tr(note.ru, note.en));
        ImGui::Dummy(ImVec2(0.0f, 6.0f));
    }

    ImGui::Dummy(ImVec2(0.0f, 10.0f));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0.0f, 8.0f));
    push_font(g_bold);
    ImGui::TextUnformatted(Tr("Уведомления VK", "VK notifications"));
    pop_font(g_bold);
    ImGui::Dummy(ImVec2(0.0f, 4.0f));
    ImGui::TextWrapped("%s", Tr(
        "Сюда уходит заявка на продление и короткое сообщение, если до конца срока три дня или меньше. Нужен токен, которому разрешены сообщения, и peer_id диалога.",
        "Renewal requests go here, and a short note when three days or fewer remain. It needs a token allowed to send messages, and the dialog peer_id."));
    const float field = std::min(460.0f, ImGui::GetContentRegionAvail().x);
    ImGui::TextUnformatted(Tr("Токен", "Token"));
    ImGui::SetNextItemWidth(field);
    ImGui::InputText("##vk_token", g_vkToken, sizeof(g_vkToken), ImGuiInputTextFlags_Password);
    ImGui::TextUnformatted("peer_id");
    ImGui::SetNextItemWidth(field);
    ImGui::InputText("##vk_peer", g_vkPeer, sizeof(g_vkPeer));
    if (ImGui::Button(Tr("Сохранить", "Save")))
        save_vk();
    ImGui::SameLine();
    if (ImGui::Button(Tr("Проверить", "Test")) && !g_vkBusy.load())
    {
        save_vk();
        send_vk_async(g_Language == Language::RU ? "larphop: проверка уведомлений." : "larphop: notification check.", nullptr);
    }
    ImGui::Dummy(ImVec2(0.0f, 8.0f));
}

void maybe_notify(const LarphopProfile::Session& session)
{
    static bool once = false;
    if (once || g_vkBusy.load())
        return;
    load_vk();
    if (g_vkToken[0] == 0 || g_vkPeer[0] == 0)
        return;
    once = true;
    const int days = LarphopProfile::DaysLeft(session, LarphopProfile::Now());
    if (days >= 0 && days <= 3 && notify_cooled("renew"))
    {
        const std::string name = session.name.empty() ? std::string("larphop") : session.name;
        char buffer[240];
        if (g_Language == Language::RU)
            std::snprintf(buffer, sizeof(buffer), "larphop\n%s: до конца доступа %d дн.", name.c_str(), days);
        else
            std::snprintf(buffer, sizeof(buffer), "larphop\n%s: %d days of access left.", name.c_str(), days);
        send_vk_async(buffer, "renew");
        return;
    }
    if (news_unseen() && notify_cooled("news"))
        send_vk_async(g_Language == Language::RU ? "larphop: на вкладке Update есть новая запись." : "larphop: Update has a new note.", "news");
}

void page_title(const char* title, const char* subtitle)
{
    push_font(g_display);
    ImGui::TextUnformatted(title);
    pop_font(g_display);
    if (subtitle && subtitle[0])
    {
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", subtitle);
        ImGui::PopTextWrapPos();
    }
    ImGui::Dummy(ImVec2(0.0f, 16.0f));
}

void draw_ready() {
    const LarphopProfile::Session session = LarphopProfile::Read();
    maybe_notify(session);
    const std::string who = session.name.empty() ? std::string("larphop") : session.name;
    char subtitle[160];
    if (session.until <= 0)
        std::snprintf(subtitle, sizeof(subtitle), "%s", who.c_str());
    else if (LarphopProfile::Expired(session, LarphopProfile::Now()))
        std::snprintf(subtitle, sizeof(subtitle), "%s — %s", who.c_str(), Tr("подписка закончилась", "subscription ended"));
    else
        std::snprintf(subtitle, sizeof(subtitle), "%s — %s %s", who.c_str(), Tr("до", "until"), LarphopProfile::Date(session.until).c_str());
    page_title(Tr("Сессия", "Session"), subtitle);

    const int phase = g_phase.load();
    const bool busy = phase == -2;
    const bool expired = LarphopProfile::Expired(session, LarphopProfile::Now());
    const float avail = ImGui::GetContentRegionAvail().x;
    const float formW = avail < 420.0f ? avail : 420.0f;
    const char* button = busy
        ? Tr("Секунду…", "One moment...")
        : (expired ? Tr("Подписка закончилась", "Subscription ended") : Tr("Открыть", "Open"));
    if (solid_button(button, ImVec2(formW, 46.0f), !busy && !expired))
        start_job();
    ImGui::Dummy(ImVec2(0.0f, 4.0f));
    if (!g_error.empty())
        ImGui::TextColored(ImVec4(0.86f, 0.55f, 0.72f, 1.0f), "%s", g_error.c_str());
    else if (phase == 3) {
        std::string note;
        {
            std::lock_guard<std::mutex> lock(g_jobMu);
            note = g_jobNote;
        }
        ImGui::TextUnformatted(note.empty() ? phase_line(phase) : auth_text(note));
    }
    else
        ImGui::TextUnformatted(phase_line(phase));
    ImGui::Dummy(ImVec2(0.0f, 12.0f));
    if (ImGui::Button(Tr("Выйти", "Sign out"), ImVec2(132.0f, 34.0f)) && !busy) {
        set_token({});
        g_authed = false;
        g_gate = Gate::Auth;
        g_pass[0] = 0;
        g_pass2[0] = 0;
    }

    ImGui::Dummy(ImVec2(0.0f, 16.0f));
    draw_steps();
}

void draw_chat() {
    refresh_hall();
    page_title(Tr("Чат", "Chat"), Tr(
        "Сообщения остаются на этом компьютере, пока общая база не подключена.",
        "Messages stay on this computer until the shared database is connected."));

    const float listH = std::max(120.0f, ImGui::GetContentRegionAvail().y - 58.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, g_dark ? ImVec4(1.0f, 1.0f, 1.0f, 0.03f) : ImVec4(0.22f, 0.14f, 0.34f, 0.04f));
    ImGui::BeginChild("##hall", ImVec2(0.0f, listH), ImGuiChildFlags_None);
    if (g_hall.empty()) {
        ImGui::TextDisabled("%s", Tr("Пока пусто. Напиши первое сообщение.", "Nothing here yet. Write the first message."));
    }
    const ImVec4 nameColor = g_dark ? ImVec4(0.72f, 0.52f, 0.94f, 1.0f) : ImVec4(0.42f, 0.24f, 0.68f, 1.0f);
    for (const LarphopProfile::HallLine& message : g_hall) {
        ImGui::TextDisabled("%s", message.stamp.c_str());
        ImGui::SameLine();
        ImGui::TextColored(nameColor, "%s", message.name.c_str());
        ImGui::TextWrapped("%s", message.text.c_str());
        ImGui::Dummy(ImVec2(0.0f, 6.0f));
    }
    if (g_chatScroll) {
        ImGui::SetScrollHereY(1.0f);
        g_chatScroll = false;
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    const float sendW = 108.0f;
    const float inputW = std::max(40.0f, ImGui::GetContentRegionAvail().x - sendW - 10.0f);
    ImGui::SetNextItemWidth(inputW);
    const bool enter = ImGui::InputText("##chat", g_chat, sizeof(g_chat), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
