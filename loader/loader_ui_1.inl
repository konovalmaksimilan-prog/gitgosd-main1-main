        g_swap = nullptr;
    }
    if (g_context) {
        g_context->Release();
        g_context = nullptr;
    }
    if (g_device) {
        g_device->Release();
        g_device = nullptr;
    }
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam))
        return 1;
    switch (msg) {
    case WM_SIZE:
        if (g_device && wParam != SIZE_MINIMIZED) {
            cleanup_rtv();
            g_swap->ResizeBuffers(0, LOWORD(lParam), HIWORD(lParam), DXGI_FORMAT_UNKNOWN, 0);
            create_rtv();
        }
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU)
            return 0;
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void push_font(ImFont* font) {
    if (font)
        ImGui::PushFont(font, font->LegacySize);
}

void pop_font(ImFont* font) {
    if (font)
        ImGui::PopFont();
}

bool solid_button(const char* label, const ImVec2& size, bool enabled) {
    const ImVec4 accent = LarphopAccent::Vec();
    ImGui::BeginDisabled(!enabled);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, enabled ? 1.0f : 0.35f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(
        std::min(1.0f, accent.x + 0.08f),
        std::min(1.0f, accent.y + 0.08f),
        std::min(1.0f, accent.z + 0.04f),
        1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(accent.x * 0.82f, accent.y * 0.82f, accent.z * 0.82f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    ImGui::EndDisabled();
    return pressed && enabled;
}

void refresh_hall() {
    const unsigned long long now = GetTickCount64();
    if (g_hallReadAt != 0 && now - g_hallReadAt <= 1200)
        return;
    const std::size_t before = g_hall.size();
    g_hall = LarphopProfile::LoadHall();
    g_hallReadAt = GetTickCount64();
    if (g_hall.size() != before)
        g_chatScroll = true;
}

void send_chat() {
    std::string text = trim_copy(g_chat);
    if (text.empty())
        return;
    const LarphopProfile::Session session = LarphopProfile::Read();
    const std::string name = session.name.empty() ? std::string("larphop") : session.name;
    if (!LarphopProfile::AppendHall(name, text))
        return;
    g_chat[0] = 0;
    g_hall = LarphopProfile::LoadHall();
    g_hallReadAt = GetTickCount64();
    g_chatScroll = true;
}

bool rail_entry(const char* id, const char* label, bool selected, bool badge = false) {
    const float h = 44.0f;
    const float w = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    ImGui::PushID(id);
    const bool pressed = ImGui::InvisibleButton("##entry", ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();
    ImGui::PopID();

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    const ImU32 accent = g_dark ? LarphopAccent::Lift() : LarphopAccent::Deep();
    const ImU32 text = selected ? accent : ImGui::GetColorU32(hovered ? ImGuiCol_Text : ImGuiCol_TextDisabled);
    if (selected || hovered) {
        const ImU32 wash = LarphopAccent::U32(selected ? 36 : 16);
        draw->AddRectFilled(min, max, wash, 8.0f);
    }
    ImFont* font = (selected && g_bold) ? g_bold : ImGui::GetFont();
    const float fontSize = ImGui::GetFontSize();
    const ImVec2 textSize = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, label);
    draw->AddText(font, fontSize, ImVec2(min.x + 12.0f, min.y + (h - textSize.y) * 0.5f), text, label);
    if (badge)
        draw->AddCircleFilled(ImVec2(max.x - 14.0f, min.y + h * 0.5f), 4.0f, accent);
    return pressed;
}

void draw_icon_pair() {
    const float flagW = 36.0f;
    const float flagH = 22.0f;
    const bool light = !g_dark;
    const ImU32 ink = light ? IM_COL32(72, 40, 120, 255) : IM_COL32(236, 226, 255, 255);
    ImDrawList* draw = ImGui::GetWindowDrawList();

    const ImVec2 langPos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##lang", ImVec2(flagW, flagH));
    DrawLegacyFlag(draw, langPos, ImVec2(langPos.x + flagW, langPos.y + flagH), g_Language == Language::RU, ImGui::IsItemHovered());
    if (ImGui::IsItemClicked())
        ToggleLanguage();

    ImGui::SameLine(0.0f, 8.0f);
    const ImVec2 themePos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##theme", ImVec2(flagH, flagH));
    DrawIconPlate(draw, themePos, flagH, ImGui::IsItemHovered(), light);
    const ImVec2 center(themePos.x + flagH * 0.5f, themePos.y + flagH * 0.5f);
    if (g_dark)
        DrawMoonIcon(draw, center, flagH * 0.26f, ink);
    else
        DrawSunIcon(draw, center, flagH * 0.26f, ink);
    if (ImGui::IsItemClicked()) {
        g_dark = !g_dark;
        apply_style(g_dark);
    }
}

void draw_mode_tabs() {
    const char* labels[2] = {Tr("Вход", "Sign in"), Tr("Регистрация", "Register")};
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float height = 32.0f;
    float x = origin.x;
    const ImU32 accent = g_dark ? LarphopAccent::Lift() : LarphopAccent::Deep();
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 quiet = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    ImFont* font = g_bold ? g_bold : ImGui::GetFont();
    const float fontSize = ImGui::GetFontSize();

    for (int i = 0; i < 2; ++i) {
        const ImVec2 textSize = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, labels[i]);
        const ImVec2 box(textSize.x + 2.0f, height);
        ImGui::SetCursorScreenPos(ImVec2(x, origin.y));
        ImGui::PushID(i);
        ImGui::InvisibleButton("##mode", box);
        if (ImGui::IsItemClicked())
            g_register = i == 1;
        ImGui::PopID();
        const bool on = g_register == (i == 1);
        ImGui::GetWindowDrawList()->AddText(font, fontSize, ImVec2(x, origin.y + (height - textSize.y) * 0.5f), on ? text : quiet, labels[i]);
        if (on)
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(x, origin.y + height - 2.0f), ImVec2(x + textSize.x, origin.y + height), accent);
        x += textSize.x + 22.0f;
    }
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + height + 16.0f));
}

void draw_auth() {
    push_font(g_display);
    ImGui::TextUnformatted(g_register ? Tr("Регистрация", "Register") : Tr("Вход", "Sign in"));
    pop_font(g_display);
    ImGui::TextDisabled("%s", Tr("Одна сессия. Вход проверяет сервер.", "One session. The server checks the sign-in."));
    ImGui::Dummy(ImVec2(0.0f, 8.0f));
    draw_mode_tabs();

    const float avail = ImGui::GetContentRegionAvail().x;
    const float formW = avail < 420.0f ? avail : 420.0f;
    ImGui::TextUnformatted(Tr("Имя", "Name"));
    ImGui::SetNextItemWidth(formW);
    ImGui::InputText("##name", g_name, sizeof(g_name));
    ImGui::TextUnformatted(Tr("Пароль", "Password"));
    ImGui::SetNextItemWidth(formW);
    ImGui::InputText("##pass", g_pass, sizeof(g_pass), ImGuiInputTextFlags_Password);
    if (g_register) {
        ImGui::TextUnformatted(Tr("Пароль ещё раз", "Password again"));
        ImGui::SetNextItemWidth(formW);
        ImGui::InputText("##pass2", g_pass2, sizeof(g_pass2), ImGuiInputTextFlags_Password);
    }
    ImGui::Dummy(ImVec2(0.0f, 6.0f));
    const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
    if (solid_button(g_register ? Tr("Создать", "Create") : Tr("Войти", "Sign in"), ImVec2(formW, 42.0f), !g_authBusy.load()) || (enter && !g_authBusy.load()))
        try_auth();
    if (!g_error.empty()) {
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + formW);
        ImGui::TextColored(ImVec4(0.86f, 0.55f, 0.72f, 1.0f), "%s", g_error.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::Dummy(ImVec2(0.0f, 10.0f));
    const ImVec2 row = ImGui::GetCursorScreenPos();
    const float iconsW = 36.0f + 8.0f + 22.0f;
    ImGui::SetCursorScreenPos(ImVec2(row.x + formW - iconsW, row.y));
    draw_icon_pair();
    ImGui::SetCursorScreenPos(ImVec2(row.x, row.y + 28.0f));
    ImGui::Dummy(ImVec2(formW, 1.0f));
}

const char* phase_line(int phase) {
    switch (phase) {
    case -2: return Tr("Готовим сессию.", "Preparing the session.");
    case 0: return Tr("Можно переключаться в игру.", "You can switch to the game.");
    case 1: return Tr("Файлы игры не прочитались.", "The game files could not be read.");
    case 2: return Tr("Игра не открылась.", "The game did not open.");
    case 3: return Tr("Не получилось подключиться.", "Could not connect.");
    default: return Tr("Когда будешь готов.", "Whenever you are ready.");
    }
}

void draw_steps() {
    struct Step {
        int stage;
        const char* ru;
        const char* en;
    };
    const Step steps[] = {
        {1, "Проверяем, что Counter-Strike 2 установлена", "Checking that Counter-Strike 2 is installed"},
        {2, "Сверяем файлы с текущей версией", "Matching the files to this version"},
        {3, "Загружаем обновления", "Loading updates"},
        {4, "Открываем игру", "Opening the game"},
        {5, "Ждём, пока клиент будет готов", "Waiting until the client is ready"},
        {6, "Подключаем larphop", "Connecting larphop"},
    };
    const int stage = chadware_stage();
    const float dt = std::max(0.0f, ImGui::GetIO().DeltaTime);
    static float shown = 0.0f;
    float target = 0.0f;
    if (stage >= 7 && stage < 8)
        target = 1.0f;
    else if (stage > 0 && stage < 7)
        target = static_cast<float>(stage) / 6.0f;
    else if (stage >= 8)
        target = shown;
    shown += (target - shown) * std::clamp(dt * 5.0f, 0.0f, 1.0f);

    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 barPos = ImGui::GetCursorScreenPos();
    const float barH = 4.0f;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(barPos, ImVec2(barPos.x + width, barPos.y + barH), LarphopAccent::U32(36), 2.0f);
    draw->AddRectFilled(barPos, ImVec2(barPos.x + width * std::clamp(shown, 0.0f, 1.0f), barPos.y + barH), LarphopAccent::U32(230), 2.0f);
    ImGui::Dummy(ImVec2(1.0f, barH + 12.0f));

    for (const Step& step : steps) {
        const bool failed = stage >= 8;
        const bool done = !failed && (stage == 7 || stage > step.stage);
        const bool current = !failed && stage == step.stage;
        const float pulse = current ? (0.65f + 0.35f * std::sin(static_cast<float>(ImGui::GetTime()) * 4.0f)) : 1.0f;
        ImVec4 color = done
            ? LarphopAccent::Vec()
            : (current ? ImVec4(0.96f, 0.95f, 0.98f, pulse) : ImVec4(0.55f, 0.52f, 0.62f, 0.85f));
        if (!g_dark && current)
            color = LarphopAccent::Vec();
        if (!g_dark && done)
            color = ImVec4(LarphopAccent::Vec().x * 0.62f, LarphopAccent::Vec().y * 0.55f, LarphopAccent::Vec().z * 0.72f, 1.0f);
        if (!g_dark && !done && !current)
            color = ImVec4(0.35f, 0.30f, 0.42f, 0.75f);
        ImGui::TextColored(color, "%s  %s", done ? "—" : (current ? "·" : " "), Tr(step.ru, step.en));
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
    }
}

std::string url_encode(const std::string& value)
{
    std::string out;
    char hex[8];
    for (unsigned char ch : value)
    {
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.')
            out.push_back(static_cast<char>(ch));
        else
        {
            std::snprintf(hex, sizeof(hex), "%%%02X", ch);
            out += hex;
        }
    }
    return out;
}

void load_vk()
{
    if (g_vkLoaded)
        return;
    g_vkLoaded = true;
    std::ifstream in(LarphopProfile::Dir() + "\\vk.txt");
    std::string line;
    while (std::getline(in, line))
    {
        if (line.rfind("token=", 0) == 0)
            std::snprintf(g_vkToken, sizeof(g_vkToken), "%s", line.c_str() + 6);
        else if (line.rfind("peer=", 0) == 0)
            std::snprintf(g_vkPeer, sizeof(g_vkPeer), "%s", line.c_str() + 5);
    }
}

void save_vk()
{
    CreateDirectoryA(LarphopProfile::Dir().c_str(), nullptr);
    std::ofstream out(LarphopProfile::Dir() + "\\vk.txt", std::ios::trunc);
    if (!out)
        return;
    out << "token=" << g_vkToken << "\n";
    out << "peer=" << g_vkPeer << "\n";
}

long long notify_stamp(const char* key)
{
    std::ifstream in(LarphopProfile::Dir() + "\\notify.txt");
    std::string line;
    const std::string prefix = std::string(key) + "=";
    while (std::getline(in, line))
    {
        if (line.rfind(prefix, 0) == 0)
            return std::atoll(line.c_str() + prefix.size());
    }
    return 0;
}

void touch_notify(const char* key)
{
    long long renew = notify_stamp("renew");
    long long news = notify_stamp("news");
    const long long now = LarphopProfile::Now();
    if (std::string(key) == "renew")
        renew = now;
    else
        news = now;
    CreateDirectoryA(LarphopProfile::Dir().c_str(), nullptr);
    std::ofstream out(LarphopProfile::Dir() + "\\notify.txt", std::ios::trunc);
    if (out)
    {
        out << "renew=" << renew << "\n";
        out << "news=" << news << "\n";
    }
}

bool notify_cooled(const char* key)
{
    const long long stamp = notify_stamp(key);
    return stamp <= 0 || LarphopProfile::Now() - stamp >= 20LL * 3600LL;
}

std::string vk_exchange(const std::string& token, const std::string& peer, const std::string& message, std::string& error)
{
    error.clear();
    if (token.empty() || peer.empty())
    {
        error = "empty";
        return {};
    }
    for (char ch : peer)
    {
        if (ch < '0' || ch > '9')
        {
            error = "peer";
            return {};
        }
    }

    const std::string body = "peer_id=" + peer
        + "&random_id=" + std::to_string(GetTickCount64() & 0x7fffffffULL)
        + "&message=" + url_encode(message)
        + "&access_token=" + url_encode(token)
        + "&v=5.199";

    HINTERNET session = WinHttpOpen(L"larphop", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)
