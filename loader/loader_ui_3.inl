    if (solid_button(Tr("Отправить", "Send"), ImVec2(sendW, 0.0f), g_chat[0] != 0) || (enter && g_chat[0] != 0))
        send_chat();
}

void draw_online() {
    const LarphopProfile::Presence presence = LarphopProfile::ReadPresence();
    page_title(Tr("Онлайн", "Online"), Tr("Сколько человек сейчас в этой игре.", "How many people are in this game right now."));
    ImGui::Dummy(ImVec2(0.0f, 8.0f));

    const int shown = presence.live && presence.code == 3 ? presence.here : 0;
    char number[16];
    std::snprintf(number, sizeof(number), "%d", shown);
    push_font(g_display);
    ImGui::SetWindowFontScale(1.35f);
    ImGui::TextUnformatted(number);
    ImGui::SetWindowFontScale(1.0f);
    pop_font(g_display);
    ImGui::Dummy(ImVec2(0.0f, 4.0f));

    const char* caption = Tr("Игра не открыта", "The game is not open");
    if (presence.live && presence.code == 3)
        caption = Tr("В этой игре", "In this game");
    else if (presence.live && presence.code == 2)
        caption = Tr("Ждём матч", "Waiting for a match");
    else if (presence.live && presence.code == 1)
        caption = Tr("Сеть недоступна", "The network is unavailable");
    else if (presence.live && presence.code == 0)
        caption = Tr("Общий комплект выключен", "The shared look is off");
    ImGui::TextDisabled("%s", caption);
    if (presence.live && presence.code == 3)
        ImGui::TextDisabled("%d %s", presence.share, Tr("с общим комплектом", "sharing a look"));
    ImGui::Dummy(ImVec2(0.0f, 8.0f));
    ImGui::TextWrapped("%s", Tr(
        "Число берётся из открытой игры. Если окно запуска одно, здесь ноль.",
        "The number comes from the open game. With only this window running, it stays at zero."));
}

void draw_plan()
{
    const LarphopProfile::Session session = LarphopProfile::Read();
    const int days = LarphopProfile::DaysLeft(session, LarphopProfile::Now());
    page_title(Tr("Подписка", "Subscription"), Tr("Срок приходит с сервера при входе.", "The term comes from the server at sign-in."));
    ImGui::Dummy(ImVec2(0.0f, 8.0f));

    const float gap = 16.0f;
    const float availW = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    const float availH = std::max(1.0f, ImGui::GetContentRegionAvail().y);
    const float cellW = std::floor((availW - gap) * 0.5f);
    const float cellH = std::max(196.0f, std::floor((availH - gap) * 0.5f));
    const ImVec4 card = LarphopAccent::Card(g_dark);
    const ImVec4 line = LarphopAccent::Line(g_dark);
    const ImVec4 accent = LarphopAccent::Vec();

    auto begin_box = [&](const char* id, bool right) {
        if (right)
            ImGui::SameLine(0.0f, gap);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, card);
        ImGui::PushStyleColor(ImGuiCol_Border, line);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f, 18.0f));
        ImGui::BeginChild(id, ImVec2(cellW, cellH), ImGuiChildFlags_Borders);
    };
    auto end_box = []() {
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
    };

    begin_box("##plan_now", false);
    ImGui::TextDisabled("%s", Tr("Сейчас", "Now"));
    char number[16] = "—";
    if (days >= 0)
        std::snprintf(number, sizeof(number), "%d", days);
    push_font(g_display);
    ImGui::SetWindowFontScale(1.7f);
    ImGui::TextUnformatted(number);
    ImGui::SetWindowFontScale(1.0f);
    pop_font(g_display);
    ImGui::TextDisabled("%s", days < 0 ? Tr("Дата не задана", "No date set") : Tr("дней осталось", "days left"));
    end_box();

    begin_box("##plan_until", true);
    ImGui::TextDisabled("%s", Tr("Срок", "Term"));
    push_font(g_bold);
    if (session.until > 0)
        ImGui::TextUnformatted(LarphopProfile::Date(session.until).c_str());
    else
        ImGui::TextUnformatted(Tr("Не задан", "Not set"));
    pop_font(g_bold);
    ImGui::Dummy(ImVec2(0.0f, 6.0f));
    ImGui::TextDisabled("%s", session.name.empty() ? "larphop" : session.name.c_str());
    end_box();

    begin_box("##plan_includes", false);
    push_font(g_bold);
    ImGui::TextUnformatted(Tr("В срок входит", "Included"));
    pop_font(g_bold);
    ImGui::Dummy(ImVec2(0.0f, 8.0f));
    const char* lines[] = {
        Tr("Комплект: ножи, оружие, перчатки, агент", "The look: knives, weapons, gloves, agent"),
        Tr("Баннихоп и плеер", "Bunnyhop and the player"),
        Tr("Чат и онлайн на этом компьютере", "Chat and online on this computer"),
        Tr("Смена цвета и сохранений", "Accent and saves"),
    };
    for (const char* item : lines)
    {
        ImGui::TextColored(accent, "%s", "·");
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::TextUnformatted(item);
    }
    end_box();

    begin_box("##plan_renew", true);
    draw_renew(session);
    end_box();
}

void draw_boot() {
    const ImVec2 windowSize = ImGui::GetWindowSize();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 edge = g_dark ? LarphopAccent::U32() : LarphopAccent::Deep();
    const float mark = 76.0f;
    const ImVec2 center(windowSize.x * 0.5f, windowSize.y * 0.42f);
    DrawLarphopMark(draw, ImVec2(center.x - mark * 0.5f, center.y - mark * 0.5f), mark, edge);

    const ImVec2 spin(center.x, center.y + mark * 0.5f + 48.0f);
    const float radius = 13.0f;
    const float thick = 2.6f;
    const float time = static_cast<float>(ImGui::GetTime());
    const float a0 = time * 5.4f;
    const float sweep = 1.15f;
    const ImU32 arc = g_dark ? IM_COL32(244, 244, 248, 235) : IM_COL32(28, 28, 34, 220);
    draw->PathArcTo(spin, radius, a0, a0 + sweep, 20);
    draw->PathStroke(arc, 0, thick);
    const ImVec2 cap0(spin.x + std::cos(a0) * radius, spin.y + std::sin(a0) * radius);
    const ImVec2 cap1(spin.x + std::cos(a0 + sweep) * radius, spin.y + std::sin(a0 + sweep) * radius);
    draw->AddCircleFilled(cap0, thick * 0.5f, arc, 12);
    draw->AddCircleFilled(cap1, thick * 0.5f, arc, 12);
}

void draw_ui() {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(display);
    ImGui::Begin(
        "##larphop",
        nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    pump_auth();
    pump_heartbeat();

    const ImVec2 windowPos = ImGui::GetWindowPos();
    const ImVec2 windowSize = ImGui::GetWindowSize();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 edge = g_dark ? LarphopAccent::U32() : LarphopAccent::Deep();

    const float close = 22.0f;
    ImGui::SetCursorScreenPos(windowPos);
    ImGui::InvisibleButton("##drag", ImVec2(windowSize.x > 80.0f ? windowSize.x - 80.0f : 1.0f, 32.0f));
    if (ImGui::IsItemActivated()) {
        ReleaseCapture();
        SendMessageW(g_hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
    }

    const ImVec2 minBtn(windowPos.x + windowSize.x - close * 2.0f - 28.0f, windowPos.y + 12.0f);
    ImGui::SetCursorScreenPos(minBtn);
    ImGui::InvisibleButton("##min", ImVec2(close, close));
    if (ImGui::IsItemClicked())
        ShowWindow(g_hwnd, SW_MINIMIZE);
    const ImU32 minInk = ImGui::IsItemHovered() ? edge : ImGui::GetColorU32(ImGuiCol_TextDisabled);
    draw->AddLine(ImVec2(minBtn.x + 5.0f, minBtn.y + 12.0f), ImVec2(minBtn.x + close - 5.0f, minBtn.y + 12.0f), minInk, 1.4f);

    const ImVec2 closeMin(windowPos.x + windowSize.x - close - 16.0f, windowPos.y + 12.0f);
    ImGui::SetCursorScreenPos(closeMin);
    ImGui::InvisibleButton("##close", ImVec2(close, close));
    if (ImGui::IsItemClicked())
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    const ImU32 closeInk = ImGui::IsItemHovered() ? edge : ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const ImVec2 closeMax(closeMin.x + close, closeMin.y + close);
    draw->AddLine(ImVec2(closeMin.x + 6.0f, closeMin.y + 6.0f), ImVec2(closeMax.x - 6.0f, closeMax.y - 6.0f), closeInk, 1.4f);
    draw->AddLine(ImVec2(closeMax.x - 6.0f, closeMin.y + 6.0f), ImVec2(closeMin.x + 6.0f, closeMax.y - 6.0f), closeInk, 1.4f);

    if (g_gate == Gate::Boot) {
        draw_boot();
        ImGui::End();
        return;
    }

    if (g_gate == Gate::Auth) {
        const float padX = 36.0f;
        const float formW = std::max(1.0f, windowSize.x - padX * 2.0f);
        ImGui::SetCursorPos(ImVec2(padX, 28.0f));
        ImGui::BeginChild("##auth", ImVec2(formW, std::max(1.0f, windowSize.y - 44.0f)), ImGuiChildFlags_None);
        draw_auth();
        ImGui::EndChild();
        ImGui::End();
        return;
    }

    ImGui::SetCursorPos(ImVec2(18.0f, 36.0f));
    const float railW = 248.0f;
    const float bodyH = ImGui::GetContentRegionAvail().y;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f, 14.0f));
    ImGui::BeginChild("##rail", ImVec2(railW, bodyH), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();
    push_font(g_bold);
    const float mark = 40.0f;
    const float wordGap = 12.0f;
    const float wordSize = 22.0f;
    const float wordW = 132.0f;
    const float inner = ImGui::GetContentRegionAvail().x;
    const float shift = std::max(0.0f, (inner - (mark + wordGap + wordW)) * 0.5f);
    if (shift > 0.0f)
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + shift);
    const ImVec2 markPos = ImGui::GetCursorScreenPos();
    DrawLarphopMark(draw, markPos, mark, edge);
    ImFont* wordFont = g_bold ? g_bold : ImGui::GetFont();
    const float wordH = wordFont->CalcTextSizeA(wordSize, FLT_MAX, 0.0f, "l").y;
    DrawLarphopWord(draw, wordFont, wordSize, ImVec2(markPos.x + mark + wordGap, markPos.y + (mark - wordH) * 0.5f), wordW, ImGui::GetColorU32(ImGuiCol_Text));
    ImGui::Dummy(ImVec2(std::max(1.0f, inner - shift), mark));
    pop_font(g_bold);
    ImGui::Dummy(ImVec2(0.0f, 18.0f));
    const ImVec2 rule = ImGui::GetCursorScreenPos();
    draw->AddLine(rule, ImVec2(rule.x + ImGui::GetContentRegionAvail().x, rule.y), ImGui::GetColorU32(ImGuiCol_Border), 1.0f);
    ImGui::Dummy(ImVec2(0.0f, 16.0f));
    if (rail_entry("open", Tr("Открыть", "Open"), g_page == 0))
        g_page = 0;
    if (rail_entry("chat", Tr("Чат", "Chat"), g_page == 1))
        g_page = 1;
    if (rail_entry("online", Tr("Онлайн", "Online"), g_page == 2))
        g_page = 2;
    const int left = LarphopProfile::DaysLeft(LarphopProfile::Read(), LarphopProfile::Now());
    if (rail_entry("plan", Tr("Подписка", "Subscription"), g_page == 4, left >= 0 && left <= 7))
        g_page = 4;
    if (rail_entry("update", "Update", g_page == 3, news_unseen()))
        g_page = 3;

    ImGui::Dummy(ImVec2(0.0f, 22.0f));
    LarphopAccent::DrawSwatches(g_dark);

    const float footerY = ImGui::GetWindowHeight() - 64.0f;
    if (ImGui::GetCursorPosY() < footerY)
        ImGui::Dummy(ImVec2(1.0f, footerY - ImGui::GetCursorPosY()));
    draw_icon_pair();
    ImGui::EndChild();
    {
        const ImVec2 railMin = ImGui::GetItemRectMin();
        const ImVec2 railMax = ImGui::GetItemRectMax();
        LarphopAccent::DrawColumnFrame(ImGui::GetWindowDrawList(), railMin, railMax, 14.0f);
    }

    ImGui::SameLine(0.0f, 12.0f);
    ImGui::BeginChild("##body", ImVec2(0.0f, bodyH), ImGuiChildFlags_None);
    ImGui::Indent(28.0f);
    ImGui::Dummy(ImVec2(0.0f, 18.0f));
    if (g_page == 1)
        draw_chat();
    else if (g_page == 2)
        draw_online();
    else if (g_page == 3)
        draw_update();
    else if (g_page == 4)
        draw_plan();
    else
        draw_ready();
    ImGui::Unindent(28.0f);
    ImGui::EndChild();
    ImGui::End();
}

ImFont* add_font(ImGuiIO& io, const char* path, float size, const ImWchar* ranges) {
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
        return nullptr;
    return io.Fonts->AddFontFromFileTTF(path, size, nullptr, ranges);
}

} // namespace

extern "C" int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    ImGui_ImplWin32_EnableDpiAwareness();
    g_Language = Language::RU;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = instance;
    wc.lpszClassName = L"Larphop";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    const int width = kAuthW;
    const int height = kAuthH;
    const int x = (GetSystemMetrics(SM_CXSCREEN) - width) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - height) / 2;
    g_hwnd = CreateWindowExW(
        WS_EX_APPWINDOW,
        wc.lpszClassName,
        L"larphop",
        WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
        x,
        y,
        width,
        height,
        nullptr,
        nullptr,
        instance,
        nullptr);

    const int corners = 2;
    DwmSetWindowAttribute(g_hwnd, 33, &corners, sizeof(corners));

    if (!create_device(g_hwnd)) {
        cleanup_device();
        UnregisterClassW(wc.lpszClassName, instance);
        return 1;
    }

    ShowWindow(g_hwnd, SW_SHOWDEFAULT);
    UpdateWindow(g_hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    const ImWchar* ranges = io.Fonts->GetGlyphRangesCyrillic();
    g_regular = add_font(io, "C:\\Windows\\Fonts\\segoeui.ttf", 18.0f, ranges);
    g_bold = add_font(io, "C:\\Windows\\Fonts\\segoeuib.ttf", 18.0f, ranges);
    g_display = add_font(io, "C:\\Windows\\Fonts\\segoeuib.ttf", 30.0f, ranges);
    g_mono = add_font(io, "C:\\Windows\\Fonts\\consola.ttf", 15.0f, io.Fonts->GetGlyphRangesDefault());
    if (!g_regular)
        g_regular = io.Fonts->AddFontDefault();
    apply_style(g_dark);

    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_device, g_context);
    std::srand(static_cast<unsigned>(std::time(nullptr)));

    bool done = false;
    unsigned long long prevTick = GetTickCount64();
    while (!done) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT)
                done = true;
        }
        if (done)
            break;
        if (!g_rtv)
            continue;

        const unsigned long long nowTick = GetTickCount64();
        const float dt = std::clamp(static_cast<float>(nowTick - prevTick) / 1000.0f, 0.0f, 0.05f);
        prevTick = nowTick;

        int wantW = kAppW;
        int wantH = kAppH;
        if (g_gate == Gate::Auth) {
            wantW = kAuthW;
