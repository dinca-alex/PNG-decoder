#pragma once
#include <cstddef>
#include <fstream>
#include <cstdint>
#include <string>
#include <vector>

#define DEFLATE 0
#define ADAPTIVE_FILTERING 0
#define ADAM_7 1


class PNGReader
{
    public:
    class Pixel
    {
        public:
        Pixel() = default;
        Pixel(uint16_t red, uint16_t green, uint16_t blue, uint16_t alpha);
        uint16_t GetRed() const;
        uint16_t GetGreen() const;
        uint16_t GetBlue() const;
        uint16_t GetAlpha() const;
        void SetRed(uint16_t red);
        void SetGreen(uint16_t green);
        void SetBlue(uint16_t blue);
        void SetAlpha(uint16_t alpha);
        bool operator==(const Pixel& rhs) const;
        bool operator<(const Pixel& rhs) const;
        bool operator>(const Pixel& rhs) const;
        public:
        uint16_t red;
        uint16_t green;
        uint16_t blue;
        uint16_t alpha;
    };
    private:
    enum class ColorType
    {
        GRAYSCALE = 0,
        RGB = 2,
        INDEXED = 3,
        GRAYSCALE_ALPHA = 4,
        RGBA = 6
    };
    enum class FilterType
    {
        NONE = 0,
        SUB = 1,
        UP = 2,
        AVERAGE = 3,
        PAETH = 4
    };

    public:
    PNGReader(std::string name);
    PNGReader(const PNGReader& rhs);
    PNGReader& operator=(const PNGReader& rhs);
    PNGReader(PNGReader&& rhs) noexcept;
    PNGReader& operator=(PNGReader&& rhs) noexcept;
    ~PNGReader() noexcept;
    const Pixel& GetPixel(int x, int y) const;
    const uint32_t GetWidth()const;
    const uint32_t GetHeight()const;
    const uint8_t GetBitDepth()const;
    void Sort();
    void Shuffle();
    std::vector<Pixel>pixels;
    std::string fileName;
    bool good = true;
    std::string errorMsg;

    private:
    struct HuffmanCode
    {
        uint32_t symbol;
        uint32_t code;
        uint32_t length;
    };
    struct PaletteChunk
    {
        uint8_t* entries = nullptr;
        uint32_t size = 0;
        bool present = false;
    }Palette;
    struct TransparencyChunk
    {
        uint8_t* entries = nullptr;
        uint32_t size = 0;
        bool present = false;
    }Transparency;

    private:
    uint32_t ReverseBytes(uint32_t bytes);
    uint32_t MatchLength(uint32_t value,uint32_t& numBits);
    uint32_t MatchDistance(uint32_t value, uint32_t& numBits);
    uint16_t PaethPredictor(uint16_t left, uint16_t upper, uint16_t upper_left) const;
    void ColorTypeRGB(uint8_t channels,uint8_t bitDepth,bool unfilter, bool interlaced);
    void ColorTypeGrayscale(uint8_t channels, uint8_t bitDepth, bool unfilter, bool interlaced);
    void ColorTypePlt(uint8_t channels, uint8_t bitDepth, bool unfilter, bool interlaced);
    Pixel MapToPixel(Pixel pix, uint8_t bitDepth);
    void CheckCRC32(uint32_t &accumulator, uint8_t byte) const;

  private:
    uint32_t lengthBase[29] = {
    3, 4, 5, 6, 7, 8, 9, 10,
    11, 13, 15, 17,
    19, 23, 27, 31,
    35, 43, 51, 59,
    67, 83, 99, 115,
    131, 163, 195, 227,
    258
};
    uint32_t lengthExtra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0,
    1, 1, 1, 1,
    2, 2, 2, 2,
    3, 3, 3, 3,
    4, 4, 4, 4,
    5, 5, 5, 5,
    0
};
    uint32_t distanceBase[30] = {
    1, 2, 3, 4,
    5, 7, 9, 13,
    17, 25, 33, 49,
    65, 97, 129, 193,
    257, 385, 513, 769,
    1025, 1537, 2049, 3073,
    4097, 6145, 8193, 12289,
    16385, 24577
};
    uint32_t distanceExtra[30] = {
    0, 0, 0, 0,
    1, 1, 2, 2,
    3, 3, 4, 4,
    5, 5, 6, 6,
    7, 7, 8, 8,
    9, 9, 10, 10,
    11, 11, 12, 12,
    13, 13
};
    size_t startX[8] = {0, 4, 0, 2, 0, 1, 0,0};
    size_t startY[8] = {0, 0, 4, 0, 2, 0, 1,0};

    size_t stepX[8] = {8, 8, 4, 4, 2, 2, 1,1};
    size_t stepY[8] = {8, 8, 8, 4, 4, 2, 2,1};
    
    private:
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> compressedData;
    std::vector<uint8_t> uncompressedData;
    static constexpr unsigned char signature[9] = {137, 80, 78, 71, 13, 10, 26, 10, 0};
};
