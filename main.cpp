
#include <SDL3/SDL.h>

#include <cstdint>
#include <string>
#include <vector>
#include <algorithm>
#include "PNGReader.h"
#include <iostream>
#include <cstring>

template <typename PixelType>
bool DisplayImage(
    const PixelType *pixels,
    int width,
    int height,
    uint32_t channelMax)
{
    if (!pixels || width <= 0 || height <= 0 || channelMax == 0)
        return false;

    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return false;
    }

    SDL_Window *window = SDL_CreateWindow(
        "PNG Viewer",
        width,
        height,
        SDL_WINDOW_RESIZABLE);

    if (!window)
    {
        SDL_Log("SDL_CreateWindow failed: %s", SDL_GetError());
        SDL_Quit();
        return false;
    }

    SDL_Renderer *renderer = SDL_CreateRenderer(window, nullptr);

    if (!renderer)
    {
        SDL_Log("SDL_CreateRenderer failed: %s", SDL_GetError());

        SDL_DestroyWindow(window);
        SDL_Quit();
        return false;
    }

    auto to16 = [channelMax](uint16_t value) -> uint16_t
    {
        uint32_t v = std::min<uint32_t>(value, channelMax);

        return static_cast<uint16_t>(
            (static_cast<uint64_t>(v) * 65535 + channelMax / 2) / channelMax);
    };

    // Buffer RGBA64.
    std::vector<uint16_t> rgba64(width * height * 4);

    for (int i = 0; i < width * height; i++)
    {
        rgba64[i * 4 + 0] = pixels[i].red;
        rgba64[i * 4 + 1] = pixels[i].green;
        rgba64[i * 4 + 2] = pixels[i].blue;
        rgba64[i * 4 + 3] = pixels[i].alpha;
    }

    SDL_Texture *texture = SDL_CreateTexture(
        renderer,
        SDL_PIXELFORMAT_RGBA64,
        SDL_TEXTUREACCESS_STATIC,
        width,
        height);

    bool uploaded = false;

    if (texture)
    {
        uploaded = SDL_UpdateTexture(
            texture,
            nullptr,
            rgba64.data(),
            width * 8);
    }

    if (!uploaded)
    {
        SDL_Log("RGBA64 unavailable, trying RGBA32.");

        if (texture)
            SDL_DestroyTexture(texture);

        texture = SDL_CreateTexture(
            renderer,
            SDL_PIXELFORMAT_RGBA32,
            SDL_TEXTUREACCESS_STATIC,
            width,
            height);

        if (texture)
        {
            std::vector<uint8_t> rgba32(width * height * 4);

            for (int i = 0; i < width * height * 4; i++)
            {
                rgba32[i] = static_cast<uint8_t>(
                    (rgba64[i] + 128) / 257);
            }

            uploaded = SDL_UpdateTexture(
                texture,
                nullptr,
                rgba32.data(),
                width * 4);
        }
    }

    if (!texture || !uploaded)
    {
        SDL_Log("Texture creation/update failed: %s", SDL_GetError());

        if (texture)
            SDL_DestroyTexture(texture);

        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();

        return false;
    }

    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);

    bool running = true;
    SDL_Event event;

    while (running)
    {
        while (SDL_PollEvent(&event))
        {
            if (event.type == SDL_EVENT_QUIT)
                running = false;
        }

        SDL_SetRenderDrawColor(renderer, 40, 40, 40, 255);
        SDL_RenderClear(renderer);

        SDL_RenderTexture(
            renderer,
            texture,
            nullptr,
            nullptr);

        SDL_RenderPresent(renderer);

        SDL_Delay(16);
    }

    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);

    SDL_Quit();

    return true;
}

int main(int argc, char *argv[])
{
    std::vector<std::string> filenames;
    bool sort = false;
    bool shuffle = false;
    bool test = false;
    if (argc < 2)
    {
        std::cout << "Usage: png_viewer <filename.png>\n";
        return 1;
    }
    for (int i = 1; i < argc; ++i)
    {
        if (!std::strcmp(argv[i], "--sort"))
            sort = true;
        else if (!std::strcmp(argv[i], "--shuffle"))
            shuffle = true;
        else if (!std::strcmp(argv[i], "--test"))
            test = true;
        else
            filenames.emplace_back(argv[i]);
    }

    // std::string filename = argv[1];

    std::vector<PNGReader> Png;
    if(test)
    {
        for (auto &entry : filenames)
        {
            Png.emplace_back(entry);
        }
        
    }
    for (auto &entry : filenames)
        Png.emplace_back(entry);
    for (int i = 0; i < Png.size(); ++i)
    {
        if (shuffle)
            Png[i].Shuffle();
        if (sort)
            Png[i].Sort();
        if(!test)
            DisplayImage(
                Png[i].pixels.data(),
                Png[i].GetWidth(),
                Png[i].GetHeight(),
                65535);
    }
}
