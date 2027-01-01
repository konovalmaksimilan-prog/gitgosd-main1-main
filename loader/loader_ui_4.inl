            wantH = g_register ? kAuthHReg : kAuthH;
        } else if (g_gate == Gate::Boot) {
            wantW = g_fromW;
            wantH = g_fromH;
            if (nowTick >= g_bootUntil)
                g_gate = Gate::Grow;
        }
        if (g_gate == Gate::Grow) {
            g_grow = std::min(1.0f, g_grow + dt / 0.65f);
            const float t = 1.0f - std::pow(1.0f - g_grow, 3.0f);
            wantW = g_fromW + static_cast<int>(static_cast<float>(kAppW - g_fromW) * t);
            wantH = g_fromH + static_cast<int>(static_cast<float>(kAppH - g_fromH) * t);
            if (g_grow >= 1.0f) {
                g_gate = Gate::App;
                wantW = kAppW;
                wantH = kAppH;
            }
        }
        place_window(wantW, wantH);
        if (g_authed && g_gate == Gate::App && nowTick >= g_nextHb) {
            g_nextHb = nowTick + 25000;
            kick_heartbeat();
        }
        if (!g_rtv)
            continue;

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        static int accentSeen = -2;
        LarphopAccent::Load();
        if (accentSeen != LarphopAccent::Index())
        {
            accentSeen = LarphopAccent::Index();
            apply_style(g_dark);
        }
        draw_ui();
        ImGui::Render();

        const float clear[4] = {
            g_dark ? 0.070f : 0.968f,
            g_dark ? 0.064f : 0.960f,
            g_dark ? 0.090f : 0.988f,
            1.0f};
        g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_context->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_swap->Present(1, 0);
    }

    if (g_worker.joinable()) {
        chadware_cancel_job();
        g_worker.join();
    }
    if (g_authThread.joinable())
        g_authThread.join();
    if (g_hbThread.joinable())
        g_hbThread.join();

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    cleanup_device();
    DestroyWindow(g_hwnd);
    UnregisterClassW(wc.lpszClassName, instance);
    return 0;
}
