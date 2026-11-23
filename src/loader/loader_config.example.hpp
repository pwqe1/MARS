#pragma once

// Copy this file to loader_config.hpp (gitignored) and set your own tunnel / Gist endpoints.
static constexpr const wchar_t* kRemoteTunnelHost = L"example.trycloudflare.com";
static constexpr int            kRemoteTunnelPort = 443;
static constexpr const wchar_t* kGistHost         = L"gist.githubusercontent.com";
static constexpr const wchar_t* kGistRawPath      = L"/YOUR_GITHUB_USERNAME/YOUR_GIST_ID/raw/mars_tunnel.txt";
