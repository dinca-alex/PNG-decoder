#include "PNGReader.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cassert>
#include <cmath>
#include <algorithm>
#include <random>
#include <iostream>
#include <stdexcept>
#include <string>

PNGReader::PNGReader(std::string name)
{
    try{
        std::ifstream file(name, std::ios::binary);
        fileName = name;
        bool IDATfound = false;
        if(!file.good())throw(std::runtime_error("File not found or can't be opened"));
        char fileType[9] = {0};
        file.read(fileType, 8);
        if(std::memcmp(fileType,signature, 8))throw(std::runtime_error("Invalid file type " + std::string(fileType)));
        uint32_t chunkDataSize;
        file.read(reinterpret_cast<char *>(&chunkDataSize), 4);
        chunkDataSize = ReverseBytes(chunkDataSize);
        char chunkType[5] = {0};
        file.read(chunkType, 4);
        if(std::strcmp(chunkType,"IHDR"))throw(std::runtime_error("File header not found"));
        file.read(reinterpret_cast<char *>(&width), 4);
        file.read(reinterpret_cast<char *>(&height), 4);
        width = ReverseBytes(width);
        height = ReverseBytes(height);
        if(width <=0 || height <= 0)throw(std::runtime_error("Invalid file size"));
        pixels.reserve(width * height + 2);
        compressedData.reserve(width * height * 4);
        uncompressedData.reserve(width * height * 10);
        unsigned char imageInfo[6] = {0};
        file.read(reinterpret_cast<char *>(imageInfo), 5);
        uint8_t bitDepth = imageInfo[0];
        uint8_t colorType = imageInfo[1];
        uint8_t compressionMethod = imageInfo[2];
        uint8_t filterMethod = imageInfo[3];
        uint8_t interlaceMethod = imageInfo[4];
        bool interlaced = false;
        if(interlaceMethod == ADAM_7)interlaced = true;
        if(compressionMethod != DEFLATE || filterMethod != ADAPTIVE_FILTERING)throw(std::runtime_error("Invalid compression or filtering method"));
        uint32_t crc32;
        file.read(reinterpret_cast<char*>(&crc32),4);
        crc32 = ReverseBytes(crc32);
        
        uint32_t accumulator = 0xFFFFFFFF;
        for(int i = 0; i < 4; ++i)
        {
            uint8_t byte = chunkType[i];
            CheckCRC32(accumulator, byte);
        }
        for(int i = 3; i >= 0; --i)
        {
            uint8_t byte = (width & (255 << i * 8)) >> (i * 8);
            CheckCRC32(accumulator, byte);
        }
        for(int i = 3; i >= 0; --i)
        {
            uint8_t byte = (height & (255 << i * 8)) >> (i * 8);
            CheckCRC32(accumulator, byte);
        }
        for(int i = 0; i < 5; ++i)
        {
            CheckCRC32(accumulator, imageInfo[i]);
        }
        accumulator ^= 0xFFFFFFFF;
        if(crc32 != accumulator)throw(std::runtime_error("Header file CRC does not match calculated value, possible file corruption\n CRC32: "
                    + std::to_string(crc32) + " Calculated value: " + std::to_string(accumulator)));
        
        accumulator = 0xFFFFFFFF;

        while (true)
        {
            accumulator = 0xFFFFFFFF;
            file.read(reinterpret_cast<char *>(&chunkDataSize), 4);
            chunkDataSize = ReverseBytes(chunkDataSize);
            file.read(chunkType, 4);
            if (!std::strcmp(chunkType, "IDAT"))
            {
                IDATfound = true;
                for (unsigned int i = 0; i < chunkDataSize; ++i)
                    compressedData.emplace_back(file.get());
                file.read(reinterpret_cast<char*>(&crc32),4);
                crc32 = ReverseBytes(crc32);
                for(int i = 0; i < 4; ++i)CheckCRC32(accumulator, chunkType[i]);
                for(auto i = compressedData.end() - chunkDataSize; i < compressedData.end(); ++i)CheckCRC32(accumulator,*i);
                accumulator ^= 0xFFFFFFFF;
                if(accumulator != crc32)throw(std::runtime_error("Data chunk CRC does not match calculated value, possible corruption\n"));
            }
            else if (!std::strcmp(chunkType, "PLTE"))
            {
                Palette.entries = new uint8_t[chunkDataSize + 1];
                file.read(reinterpret_cast<char *>(Palette.entries), chunkDataSize);
                file.read(reinterpret_cast<char*>(&crc32),4);
                crc32 = ReverseBytes(crc32);
                for(int i = 0; i < 4; ++i)CheckCRC32(accumulator, chunkType[i]);
                for(int i = 0; i < chunkDataSize; ++i)CheckCRC32(accumulator, Palette.entries[i]);
                accumulator ^= 0xFFFFFFFF;
                Palette.present = true;
                Palette.size = chunkDataSize;
                if(accumulator != crc32)
                {
                    delete [] Palette.entries;
                    Palette.entries = nullptr;
                    Palette.size = 0;
                    Palette.present = false;
                    throw(std::runtime_error("Palette chunk CRC does not match calculated value, possible corruption of data\n"));
                }
            }
            else if (!std::strcmp(chunkType, "tRNS"))
            {
                Transparency.entries = new uint8_t[chunkDataSize + 1];
                file.read(reinterpret_cast<char *>(Transparency.entries), chunkDataSize);
                file.read(reinterpret_cast<char*>(&crc32),4);
                crc32 = ReverseBytes(crc32);
                for(int i = 0; i < 4; ++i)CheckCRC32(accumulator, chunkType[i]);
                for(int i = 0; i < chunkDataSize; ++i)CheckCRC32(accumulator,Transparency.entries[i]);
                accumulator ^= 0xFFFFFFFF;
                Transparency.present = true;
                Transparency.size = chunkDataSize;
                if(accumulator != crc32)
                {
                    delete[] Transparency.entries;
                    Transparency.entries = nullptr;
                    Transparency.size = 0;
                    Transparency.present = false;
                    std::cerr << "Calculated crc for transparency chunk doesn't match found value, ignoring chunk, possible corruption\n";
                }
            }
            else if (!std::strcmp(chunkType, "IEND"))
            {
                accumulator = 0xFFFFFFFF;
                for(int i = 0; i < 4; ++i)CheckCRC32(accumulator, chunkType[i]);
                accumulator ^= 0xFFFFFFFF;
                //std::cout << "0x" << std::hex << std::uppercase << accumulator << std::dec << std::endl;
                break;
            }
            else
                file.seekg(chunkDataSize + 4, std::ios::cur);
            //file.read(reinterpret_cast<char*>(&crc32),4);
        }
        if(!IDATfound) throw(std::runtime_error("No IDAT chunk found!"));
        uint8_t BFINAL = 1;
        uint8_t fixedHuffman = 1;
        uint8_t dynamicHuffman = 1 << 1;
        uint8_t stored = 0;
        uint8_t huffmanMask = 1 + (1 << 1);
        uint8_t byteBits = 0;
        uint32_t bitBuffer = 0;
        unsigned int readBits = 8;
        unsigned int numBits = 0;
        unsigned int currentByte = 2;
        bool not_final_block = true;
        bool not_end_of_block = true;
        int blockCount = 0;
        while (not_final_block)
        {
            blockCount++;
            bitBuffer = 0;
            not_end_of_block = true;
            if (readBits == 8)
            {
                byteBits = compressedData[currentByte++];
                readBits = 0;
            }
            bitBuffer |= (byteBits & 1);
            byteBits >>= 1;
            readBits++;
            if (readBits == 8)
            {
                byteBits = compressedData[currentByte++];
                readBits = 0;
            }
            if (bitBuffer & BFINAL)not_final_block = false;
            bitBuffer = 0;
            bitBuffer |= (byteBits & 1);
            byteBits >>= 1;
            readBits++;
            if (readBits == 8)
            {
                byteBits = compressedData[currentByte++];
                readBits = 0;
            }
            bitBuffer |= (byteBits & 1) << 1;
            byteBits >>= 1;
            readBits++;
            if (readBits == 8)
            {
                byteBits = compressedData[currentByte++];
                readBits = 0;
            }
            if ((bitBuffer & huffmanMask) == fixedHuffman)
            {
                bitBuffer = 0;
                while (not_end_of_block)
                {
                    bitBuffer <<= 1;
                    bitBuffer |= (byteBits & 1);
                    numBits++;
                    byteBits >>= 1;
                    readBits++;
                    if (readBits == 8)
                    {
                        byteBits = compressedData[currentByte++];
                        readBits = 0;
                    }
                    if (numBits == 7)
                    {
                        int value = bitBuffer;
                        value += 256;
                        if (value >= 256 && value <= 279)
                        {
                            bitBuffer = 0;
                            if (value == 256)not_end_of_block = false;
                            if (value > 256)
                            {
                                uint32_t nBits;
                                uint32_t length = MatchLength(value, nBits);
                                uint32_t extra = 0;
                                uint32_t distance = 0;
                                for (int i = 0; i < nBits; ++i)
                                {
                                    extra |= ((byteBits & 1) << i);
                                    byteBits >>= 1;
                                    readBits++;
                                    if (readBits == 8)
                                    {
                                        byteBits = compressedData[currentByte++];
                                        readBits = 0;
                                    }
                                }
                                length += extra;
                                for (int i = 0; i < 5; ++i)
                                {
                                    distance <<= 1;
                                    distance |= (byteBits & 1);
                                    byteBits >>= 1;
                                    readBits++;
                                    if (readBits == 8)
                                    {
                                        byteBits = compressedData[currentByte++];
                                        readBits = 0;
                                    }
                                }
                                uint32_t actualDistance = MatchDistance(distance, nBits);
                                extra = 0;
                                for (int i = 0; i < nBits; ++i)
                                {
                                    extra |= ((byteBits & 1) << i);
                                    byteBits >>= 1;
                                    readBits++;
                                    if (readBits == 8)
                                    {
                                        byteBits = compressedData[currentByte++];
                                        readBits = 0;
                                    }
                                }
                                actualDistance += extra;
                                for (uint32_t i = 0; i < length; ++i)
                                {
                                    uncompressedData.emplace_back(
                                        uncompressedData[uncompressedData.size() - actualDistance]);
                                }
                            }
                            numBits = 0;
                            continue;
                        }
                    }
                    if (numBits == 8)
                    {
                        int32_t value1 = bitBuffer;
                        int value2 = bitBuffer;
                        value1 -= 48;
                        value2 += 280 - 192;
                        if (value1 >= 0 && value1 <= 143)
                        {
                            bitBuffer = 0;
                            uncompressedData.emplace_back(value1);
                            numBits = 0;
                            continue;
                        }
                        if (value2 >= 280 && value2 <= 287)
                        {
                            bitBuffer = 0;
                            if (value2 >= 280 && value2 <= 285)
                            {
                                uint32_t nBits;
                                uint32_t length = MatchLength(value2, nBits);
                                uint32_t extra = 0;
                                uint32_t distance = 0;
                                for (int i = 0; i < nBits; ++i)
                                {
                                    extra |= ((byteBits & 1) << i);
                                    byteBits >>= 1;
                                    readBits++;
                                    if (readBits == 8)
                                    {
                                        byteBits = compressedData[currentByte++];
                                        readBits = 0;
                                    }
                                }
                                length += extra;
                                for (int i = 0; i < 5; ++i)
                                {
                                    distance <<= 1;
                                    distance |= (byteBits & 1);
                                    byteBits >>= 1;
                                    readBits++;
                                    if (readBits == 8)
                                    {
                                        byteBits = compressedData[currentByte++];
                                        readBits = 0;
                                    }
                                }
                                uint32_t actualDistance = MatchDistance(distance, nBits);
                                extra = 0;
                                for (int i = 0; i < nBits; ++i)
                                {
                                    extra |= ((byteBits & 1) << i);
                                    byteBits >>= 1;
                                    readBits++;
                                    if (readBits == 8)
                                    {
                                        byteBits = compressedData[currentByte++];
                                        readBits = 0;
                                    }
                                }
                                actualDistance += extra;
                                for (uint32_t i = 0; i < length; ++i)
                                {
                                    uncompressedData.emplace_back(
                                        uncompressedData[uncompressedData.size() - actualDistance]);
                                }
                            }
                            numBits = 0;
                            continue;
                        }
                    }
                    if (numBits == 9)
                    {
                        int value = bitBuffer;
                        value -= 400;
                        value += 144;
                        if (value >= 144 && value <= 255)
                        {
                            bitBuffer = 0;
                            uncompressedData.emplace_back(uint8_t(value));
                            numBits = 0;
                            continue;
                        }
                    }
                }
                continue;
            }
            if ((bitBuffer & huffmanMask) == stored)
            {
                bitBuffer = 0;
                uint16_t LEN = 0;
                uint16_t NLEN = 0;
                LEN = uint16_t(compressedData[currentByte]) | (uint16_t(compressedData[currentByte + 1]) << 8);
                NLEN = uint16_t(compressedData[currentByte + 2]) | (uint16_t(compressedData[currentByte + 3]) << 8);
                readBits = 8;
                if (currentByte + 4 < compressedData.size())
                    currentByte += 4;
                //assert((LEN ^ NLEN) == 0xFFFF);
                for (int i = 0; i < LEN; ++i)
                {
                    uncompressedData.emplace_back(compressedData[currentByte++]);
                }
                continue;
            }
            if ((bitBuffer & huffmanMask) == dynamicHuffman)
            {
                bitBuffer = 0;
                int32_t HLIT = 0;
                int32_t HDIST = 0;
                int32_t HCLEN = 0;
                for (int i = 0; i < 5; ++i)
                {
                    bitBuffer |= ((byteBits & 1) << i);
                    byteBits >>= 1;
                    readBits++;
                    if (readBits == 8)
                    {
                        byteBits = compressedData[currentByte++];
                        readBits = 0;
                    }
                }
                HLIT = bitBuffer + 257;
                bitBuffer = 0;
                for (int i = 0; i < 5; ++i)
                {
                    bitBuffer |= ((byteBits & 1) << i);
                    byteBits >>= 1;
                    readBits++;
                    if (readBits == 8)
                    {
                        byteBits = compressedData[currentByte++];
                        readBits = 0;
                    }
                }
                HDIST = bitBuffer + 1;
                bitBuffer = 0;
                numBits = 0;
                for (int i = 0; i < 4; ++i)
                {
                    bitBuffer |= ((byteBits & 1) << i);
                    byteBits >>= 1;
                    readBits++;
                    if (readBits == 8)
                    {
                        byteBits = compressedData[currentByte++];
                        readBits = 0;
                    }
                }
                HCLEN = bitBuffer + 4;

                bitBuffer = 0;
                uint32_t codeLengthOrder[19] =
                    {
                        16, 17, 18, 0, 8, 7, 9, 6, 10,
                        5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
                std::vector<uint32_t> codeLengths(19, 0);
                for (int i = 0; i < HCLEN; ++i)
                {
                    for (int j = 0; j < 3; ++j)
                    {
                        bitBuffer |= ((byteBits & 1) << j);
                        byteBits >>= 1;
                        readBits++;
                        if (readBits == 8)
                        {
                            readBits = 0;
                            byteBits = compressedData[currentByte++];
                        }
                    }
                    codeLengths[codeLengthOrder[i]] = bitBuffer;
                    bitBuffer = 0;
                    numBits = 0;
                }

                std::vector<uint32_t> count(10, 0);
                for (uint32_t &l : codeLengths)
                    count[l]++;
                count[0] = 0;
                std::vector<uint32_t> nextCode(10, 0);
                uint32_t code = 0;
                for (int i = 1; i < 8; ++i)
                {
                    code = (code + count[i - 1]) << 1;
                    nextCode[i] = code;
                }
                std::vector<uint32_t> codes(19, 0);
                for (int i = 0; i < 19; ++i)
                {
                    if (codeLengths[i] != 0)
                        codes[i] = nextCode[codeLengths[i]]++;
                }
                bitBuffer = 0;
                numBits = 0;
                std::vector<uint32_t> decoded(HLIT + HDIST, 0);
                for (int i = 0; i < HLIT + HDIST; ++i)
                {
                    bool decodeError = false;
                    bool flag3 = true;
                    while (flag3)
                    {
                        bitBuffer <<= 1;
                        bitBuffer |= (byteBits & 1);
                        numBits++;
                        byteBits >>= 1;
                        readBits++;
                        if (readBits == 8)
                        {
                            byteBits = compressedData[currentByte++];
                            readBits = 0;
                        }
                        for (int j = 0; j < 19; j++)
                        {
                            if (bitBuffer == codes[j] && numBits == codeLengths[j])
                            {
                                numBits = 0;
                                if (j < 16)
                                {
                                    decoded[i] = j;
                                    bitBuffer = 0;
                                    flag3 = false;
                                    break;
                                }
                                if (j == 16)
                                {
                                    bitBuffer = 0;
                                    for (int k = 0; k < 2; ++k)
                                    {
                                        bitBuffer |= ((byteBits & 1) << k);
                                        byteBits >>= 1;
                                        readBits++;
                                        if (readBits == 8)
                                        {
                                            byteBits = compressedData[currentByte++];
                                            readBits = 0;
                                        }
                                    }
                                    bitBuffer += 3;
                                    for (int k = 0; k < bitBuffer; ++k)
                                        if (i != 0)
                                            decoded[i + k] = decoded[i - 1];
                                    i += bitBuffer - 1;
                                    bitBuffer = 0;
                                    flag3 = false;
                                    break;
                                }
                                if (j == 17)
                                {
                                    bitBuffer = 0;
                                    for (int k = 0; k < 3; ++k)
                                    {
                                        bitBuffer |= ((byteBits & 1) << k);
                                        byteBits >>= 1;
                                        readBits++;
                                        if (readBits == 8)
                                        {
                                            byteBits = compressedData[currentByte++];
                                            readBits = 0;
                                        }
                                    }
                                    bitBuffer += 3;
                                    for (int k = 0; k < bitBuffer; ++k)
                                        decoded[i + k] = 0;
                                    i += bitBuffer - 1;
                                    bitBuffer = 0;
                                    flag3 = false;
                                    break;
                                }
                                if (j == 18)
                                {
                                    bitBuffer = 0;
                                    for (int k = 0; k < 7; ++k)
                                    {
                                        bitBuffer |= ((byteBits & 1) << k);
                                        byteBits >>= 1;
                                        readBits++;
                                        if (readBits == 8)
                                        {
                                            byteBits = compressedData[currentByte++];
                                            readBits = 0;
                                        }
                                    }
                                    bitBuffer += 11;
                                    for (int k = 0; k < bitBuffer; ++k)
                                        decoded[i + k] = 0;
                                    i += bitBuffer - 1;
                                    bitBuffer = 0;
                                    flag3 = false;
                                    break;
                                }
                            }
                        }
                        if (flag3 && numBits >= 7)
                        {
                            decodeError = true;
                            break;
                        }
                    }
                    if (decodeError)
                        break;
                }
                std::vector<uint32_t> literalLength(HLIT, 0);
                std::vector<uint32_t> distanceCode(HDIST, 0);
                for (int i = 0; i < HLIT; ++i)
                    literalLength[i] = decoded[i];
                for (int i = 0; i < HDIST; ++i)
                    distanceCode[i] = decoded[i + HLIT];
                count.assign(16, 0);
                for (auto &l : literalLength)
                    count[l]++;
                count[0] = 0;
                std::vector<uint32_t> literalLengthNext(16, 0);
                code = 0;
                for (int i = 1; i < 16; ++i)
                {
                    code = (code + count[i - 1]) << 1;
                    literalLengthNext[i] = code;
                }
                std::vector<uint32_t> literalLengthCodes(HLIT, 0);
                for (int i = 0; i < HLIT; ++i)
                {
                    if (literalLength[i] != 0)
                        literalLengthCodes[i] = literalLengthNext[literalLength[i]]++;
                }
                count.assign(16, 0);
                std::vector<uint32_t> distanceCodes(HDIST, 0);
                std::vector<uint32_t> distanceCodesNext(16, 0);
                for (auto &d : distanceCode)
                    count[d]++;
                count[0] = 0;
                code = 0;
                for (int i = 1; i < 16; ++i)
                {
                    code = (code + count[i - 1]) << 1;
                    distanceCodesNext[i] = code;
                }
                for (int i = 0; i < HDIST; ++i)
                {
                    if (distanceCode[i] != 0)
                        distanceCodes[i] = distanceCodesNext[distanceCode[i]]++;
                }
                std::vector<HuffmanCode> literalLengthTable;
                std::vector<HuffmanCode> distanceTable;

                for (uint32_t i = 0; i < HLIT; ++i)
                {
                    uint32_t len = literalLength[i];

                    if (len != 0)
                    {
                        HuffmanCode entry;

                        entry.symbol = i;
                        entry.code = literalLengthCodes[i];
                        entry.length = len;
                        literalLengthTable.emplace_back(entry);
                    }
                }
                for (uint32_t i = 0; i < HDIST; ++i)
                {
                    uint32_t len = distanceCode[i];

                    if (len != 0)
                    {
                        HuffmanCode entry;

                        entry.symbol = i;
                        entry.code = distanceCodes[i];
                        entry.length = len;
                        distanceTable.emplace_back(entry);
                    }
                }
                uint32_t minLength = 15;
                uint32_t minDistance = 15;

                for (const auto &entry : literalLengthTable)
                {
                    if (entry.length < minLength)
                        minLength = entry.length;
                }
                for (const auto &entry : distanceTable)
                {
                    if (entry.length < minDistance)
                        minDistance = entry.length;
                }
                bitBuffer = 0;
                numBits = 0;
                uint32_t symbol = 0;
                bool found = false;
                bool end_of_block = false;

                std::vector<std::vector<int32_t>> lookup(16);

                for (uint32_t len = 1; len <= 15; ++len)
                    lookup[len].assign(1u << len, -1);

                for (const auto &entry : literalLengthTable)
                    lookup[entry.length][entry.code] = entry.symbol;

                std::vector<std::vector<int32_t>> distanceLookup(16);

                for (uint32_t len = 1; len <= 15; ++len)
                    distanceLookup[len].assign(1u << len, -1);

                for (const auto &entry : distanceTable)
                    distanceLookup[entry.length][entry.code] = entry.symbol;

                while (!end_of_block)
                {
                    for (uint32_t len = minLength; len <= 15; ++len)
                    {
                        while (numBits < len)
                        {
                            bitBuffer = ((bitBuffer << 1) | (byteBits & 1));
                            byteBits >>= 1;
                            readBits++;
                            numBits++;
                            if (readBits == 8)
                            {
                                byteBits = compressedData[currentByte++];
                                readBits = 0;
                            }
                        }
                        int32_t decodedSymbol = lookup[len][bitBuffer];

                        if (decodedSymbol != -1)
                        {
                            found = true;
                            symbol = decodedSymbol;
                        }

                        if (found)
                            break;
                    }
                    bitBuffer = 0;
                    numBits = 0;
                    if (!found)break;
                    found = false;
                    if (symbol < 256)
                        uncompressedData.emplace_back(symbol);
                    else if (symbol == 256)
                    {
                        end_of_block = true;
                        break;
                    }
                    else
                    {
                        uint32_t length;
                        uint32_t index = symbol - 257;
                        length = lengthBase[index];
                        while (numBits < lengthExtra[index])
                        {
                            bitBuffer |= (byteBits & 1) << numBits++;
                            byteBits >>= 1;
                            readBits++;
                            if (readBits == 8)
                            {
                                byteBits = compressedData[currentByte++];
                                readBits = 0;
                            }
                        }
                        length += bitBuffer;
                        bitBuffer = 0;
                        numBits = 0;

                        for (uint32_t len = minDistance; len <= 15; ++len)
                        {
                            while (numBits < len)
                            {
                                bitBuffer = ((bitBuffer << 1) | (byteBits & 1));
                                byteBits >>= 1;
                                readBits++;
                                numBits++;
                                if (readBits == 8)
                                {
                                    byteBits = compressedData[currentByte++];
                                    readBits = 0;
                                }
                            }
                            int32_t decodedSymbol = distanceLookup[len][bitBuffer];

                            if (decodedSymbol != -1)
                            {
                                found = true;
                                symbol = decodedSymbol;
                            }
                            if (found)
                                break;
                        }
                        if (!found)break;
                        found = false;
                        bitBuffer = 0;
                        numBits = 0;
                        uint32_t dist = distanceBase[symbol];
                        while (numBits < distanceExtra[symbol])
                        {
                            bitBuffer |= (byteBits & 1) << numBits++;
                            byteBits >>= 1;
                            readBits++;
                            if (readBits == 8)
                            {
                                byteBits = compressedData[currentByte++];
                                readBits = 0;
                            }
                        }
                        dist += bitBuffer;
                        bitBuffer = 0;
                        numBits = 0;
                        uint32_t oldSize = uncompressedData.size();

                        uncompressedData.resize(oldSize + length);

                        for (uint32_t i = 0; i < length; ++i)
                        {
                            uncompressedData[oldSize + i] =
                                uncompressedData[oldSize + i - dist];
                        }
                    }
                }
            }
        }
        bool unfilter = true;
        uint8_t channels = 0;
        /*
        std::cout << "Color type: " << (int)colorType << std::endl;
        std::cout << "Bit depth: " << (int)bitDepth << std::endl;
        std::cout << "tRNS found: " << Transparency.present << std::endl;
        std::cout << "PLTE entries: " << Palette.size / 3 << std::endl;
        std::cout << "tRNS entries: " << Transparency.size << std::endl;
        */
        
        pixels.reserve(width * height);
        pixels.resize(width * height);
        switch (colorType)
        {
        case (int)ColorType::GRAYSCALE:
            channels = 1;
            if(bitDepth != 1 &&
                bitDepth != 2 &&
                bitDepth != 4 &&
                bitDepth != 8 &&
                bitDepth != 16)throw(std::runtime_error("Invalid bit depth for color type: Grayscale, bit depth = " + std::to_string(bitDepth)));
            ColorTypeGrayscale(channels, bitDepth,unfilter, interlaced);
            break;
        case (int)ColorType::RGB:
            channels = 3;
            if(bitDepth != 8 &&
                bitDepth != 16)throw(std::runtime_error("Invalid bit depth for color type: RGB, bit depth = " + std::to_string(bitDepth)));
            ColorTypeRGB(channels, bitDepth,unfilter,interlaced);
            break;
        case (int)ColorType::INDEXED:
            channels = 1;
            if(bitDepth != 1 &&
                bitDepth != 2 &&
                bitDepth != 4 &&
                bitDepth != 8)throw(std::runtime_error("Invalid bit depth for color type: PLT, bit depth = " + std::to_string(bitDepth))); 
            ColorTypePlt(channels, bitDepth,unfilter,interlaced);
            break;
        case (int)ColorType::GRAYSCALE_ALPHA:
            channels = 2;
            if(bitDepth != 8 &&
                bitDepth != 16)throw(std::runtime_error("Invalid bit depth for color type: Grayscale alpha, bit depth = " + std::to_string(bitDepth))); 
            ColorTypeGrayscale(channels, bitDepth,unfilter,interlaced);
            break;
        case (int)ColorType::RGBA:
            channels = 4;
            if(bitDepth != 8 &&
                bitDepth != 16)throw(std::runtime_error("Invalid bit depth for color type: RGBA, bit depth = " + std::to_string(bitDepth))); 
            ColorTypeRGB(channels, bitDepth,unfilter, interlaced);
            break;
        default:
            throw(std::runtime_error("Unrecognized color type: " + std::to_string(colorType)));
            break;
        }

        compressedData.clear();
        compressedData.shrink_to_fit();
        uncompressedData.clear();
        uncompressedData.shrink_to_fit();
    }
    catch(std::runtime_error error)
    {
        good = false;
        errorMsg = error.what();
        std::cerr<< errorMsg << std::endl;
        pixels.clear();
        width = 100;
        height = 100;
        for(int y = 0; y < height; y++)
            for(int x = 0; x < width; ++x)
                pixels.emplace_back(65535,65535,65535,65535);
    }
}

PNGReader::PNGReader(const PNGReader &rhs)
{
    width = rhs.width;
    height = rhs.height;
    if(rhs.Transparency.present)
    {
        Transparency.entries = new uint8_t[rhs.Transparency.size +1];
        for(int i = 0; i < rhs.Transparency.size; ++i)Transparency.entries[i] = rhs.Transparency.entries[i];
        Transparency.present = true;
    }
    if(rhs.Palette.present)
    {
        Palette.entries = new uint8_t[rhs.Palette.size + 1];
        for(int i = 0; i < rhs.Palette.size; ++i)Palette.entries[i] = rhs.Palette.entries[i];
        Palette.present = true;
    }
    pixels.reserve(rhs.pixels.size());
    for(const auto& entry : rhs.pixels)pixels.emplace_back(entry);
}

PNGReader &PNGReader::operator=(const PNGReader &rhs)
{
    pixels.clear();
    pixels.shrink_to_fit();
    delete[] Transparency.entries;
    Transparency.entries = nullptr;
    Transparency.present = false;
    delete[] Palette.entries;
    Palette.entries = nullptr;
    Palette.present = false;
    width = 0;
    height = 0;
    width = rhs.width;
    height = rhs.height;
    if(rhs.Transparency.present)
    {
        Transparency.entries = new uint8_t[rhs.Transparency.size +1];
        for(int i = 0; i < rhs.Transparency.size; ++i)Transparency.entries[i] = rhs.Transparency.entries[i];
        Transparency.present = true;
    }
    if(rhs.Palette.present)
    {
        Palette.entries = new uint8_t[rhs.Palette.size + 1];
        for(int i = 0; i < rhs.Palette.size; ++i)Palette.entries[i] = rhs.Palette.entries[i];
        Palette.present = true;
    }
    pixels.reserve(rhs.pixels.size());
    for(const auto& entry : rhs.pixels)pixels.emplace_back(entry);
    return *this;
}

PNGReader::~PNGReader() noexcept
{
    delete[] Palette.entries;
    Palette.entries = nullptr;
    delete[] Transparency.entries;
    Transparency.entries = nullptr;
}

const PNGReader::Pixel &PNGReader::GetPixel(int x, int y) const
{
    return pixels[y * width + x];
}

const uint32_t PNGReader::GetWidth() const
{
    return width;
}

const uint32_t PNGReader::GetHeight() const
{
    return height;
}

const uint8_t PNGReader::GetBitDepth() const
{
    return 16;
}

void PNGReader::Sort()
{
    std::sort(pixels.begin(), pixels.end());
}

void PNGReader::Shuffle()
{
    std::shuffle(pixels.begin(), pixels.end(), std::mt19937(std::random_device()()));
}

uint32_t PNGReader::ReverseBytes(uint32_t bytes)
{
    uint32_t byteMask = 255;
    unsigned char bytesArr = 0;
    uint32_t reversed = 0;
    for (int i = 3; i >= 0; --i)
    {
        bytesArr = char(bytes & byteMask);
        reversed |= uint32_t(bytesArr) << (i * 8);
        bytes = bytes >> 8;
    }
    return reversed;
}

uint32_t PNGReader::MatchLength(uint32_t value, uint32_t &numBits)
{
    if (value >= 257 && value <= 264)
    {
        numBits = 0;
        return value - 254;
    }

    if (value >= 265 && value <= 268)
    {
        numBits = 1;
        return 11 + (value - 265) * 2;
    }

    if (value >= 269 && value <= 272)
    {
        numBits = 2;
        return 19 + (value - 269) * 4;
    }

    if (value >= 273 && value <= 276)
    {
        numBits = 3;
        return 35 + (value - 273) * 8;
    }

    if (value >= 277 && value <= 280)
    {
        numBits = 4;
        return 67 + (value - 277) * 16;
    }

    if (value >= 281 && value <= 284)
    {
        numBits = 5;
        return 131 + (value - 281) * 32;
    }

    if (value == 285)
    {
        numBits = 0;
        return 258;
    }
}

uint32_t PNGReader::MatchDistance(uint32_t value, uint32_t &numBits)
{
    if (value >= 0 && value <= 3)
    {
        numBits = 0;
        return value + 1;
    }

    if (value >= 4 && value <= 5)
    {
        numBits = 1;
        return 5 + (value - 4) * 2;
    }

    if (value >= 6 && value <= 7)
    {
        numBits = 2;
        return 9 + (value - 6) * 4;
    }

    if (value >= 8 && value <= 9)
    {
        numBits = 3;
        return 17 + (value - 8) * 8;
    }

    if (value >= 10 && value <= 11)
    {
        numBits = 4;
        return 33 + (value - 10) * 16;
    }

    if (value >= 12 && value <= 13)
    {
        numBits = 5;
        return 65 + (value - 12) * 32;
    }

    if (value >= 14 && value <= 15)
    {
        numBits = 6;
        return 129 + (value - 14) * 64;
    }

    if (value >= 16 && value <= 17)
    {
        numBits = 7;
        return 257 + (value - 16) * 128;
    }

    if (value >= 18 && value <= 19)
    {
        numBits = 8;
        return 513 + (value - 18) * 256;
    }

    if (value >= 20 && value <= 21)
    {
        numBits = 9;
        return 1025 + (value - 20) * 512;
    }

    if (value >= 22 && value <= 23)
    {
        numBits = 10;
        return 2049 + (value - 22) * 1024;
    }

    if (value >= 24 && value <= 25)
    {
        numBits = 11;
        return 4097 + (value - 24) * 2048;
    }

    if (value >= 26 && value <= 27)
    {
        numBits = 12;
        return 8193 + (value - 26) * 4096;
    }

    if (value >= 28 && value <= 29)
    {
        numBits = 13;
        return 16385 + (value - 28) * 8192;
    }
}

uint16_t PNGReader::PaethPredictor(uint16_t left, uint16_t upper, uint16_t upper_left) const
{
    int32_t p = left + upper - upper_left;
    int32_t pa = std::abs(p - left);
    int32_t pb = std::abs(p - upper);
    int32_t pc = std::abs(p - upper_left);
    if (pa <= pb && pa <= pc)
        return left;
    else if (pb <= pc)
        return upper;
    else
        return upper_left;
}

void PNGReader::ColorTypeRGB(uint8_t channels, uint8_t bitDepth,bool unfilter, bool interlaced)
{
    unsigned int bytesPerPixel = (channels * bitDepth) / 8;
    unsigned int bytesPerChannel = bytesPerPixel / channels;
    if(bitDepth != 8 && bitDepth != 16)throw(std::runtime_error("Incorrect bit depth!!!"));
    //uint32_t scanlineSize = 1 + width * bytesPerPixel;
    Pixel color(0,0,0,0);
    if(Transparency.present)
    {
        color.SetRed( (uint16_t)Transparency.entries[1] | ((uint16_t)Transparency.entries[0] << 8) );
        color.SetGreen( (uint16_t)Transparency.entries[3] | ((uint16_t)Transparency.entries[2] << 8) );
        color.SetBlue( (uint16_t)Transparency.entries[5] | ((uint16_t)Transparency.entries[4] << 8) );
    }
    
    uint32_t index = 0;

    for(size_t pass = 0; pass < 7; ++pass)
    {
        size_t passHeight, passWidth;
        if(width < startX[pass]) passWidth = 0;
        else passWidth = (size_t)std::ceil( (float)(width - startX[pass])/(float)stepX[pass] );
        if(height < startY[pass]) passHeight = 0;
        else passHeight = (size_t)std::ceil( (float)(height - startY[pass])/(float)stepY[pass] );
        if(!interlaced)
        {
            pass = 7;
            passWidth = width;
            passHeight = height;
        } 
        if(passWidth == 0 || passHeight == 0)continue;
        //size_t bytesPerPixel = channels * bitDepth / 8;
        size_t scanLineSize = passWidth * bytesPerPixel + 1; 
        

        for (uint32_t y = 0; y < passHeight; ++y)
        {
            uint8_t filterType = uncompressedData[index++];
            //uint32_t rowStart = y * scanlineSize + 1;
            if(!unfilter) filterType = (uint32_t)FilterType::NONE;

            if (filterType == (uint32_t)FilterType::NONE)
            {
                for (uint32_t x = 0; x < passWidth; ++x)
                {
                    //uint32_t index = rowStart + x * bytesPerPixel;
                    uint16_t r = 0;
                    uint16_t g = 0;
                    uint16_t b = 0;
                    uint16_t a = 0;

                    for (int k = 0; k < bytesPerChannel; ++k)
                    {
                        r = (r << 8) | (uncompressedData[index + k]);
                        g = (g << 8) | (uncompressedData[index + bytesPerChannel + k]);
                        b = (b << 8) | uncompressedData[index + 2 * bytesPerChannel + k];
                        channels == 4 ? 
                            a = (a << 8) | uncompressedData[index + 3 * bytesPerChannel + k] :
                            a = (1U << bitDepth) - 1;
                        if(Transparency.present && Pixel(r,g,b,a) == color)a = 0;
                    }
                    index += channels * bytesPerChannel;
                    if (bitDepth == 8)
                    {
                        r = (float(r) / 255.0f) * 65535.0f;
                        g = (float(g) / 255.0f) * 65535.0f;
                        b = (float(b) / 255.0f) * 65535.0f;
                        a = (float(a) / 255.0f) * 65535.0f;
                    }
                    pixels[ (startY[pass] + y * stepY[pass]) * width + startX[pass] + x * stepX[pass] ] = Pixel(r,g,b,a);
                }
            }
            else if (filterType == (uint32_t)FilterType::SUB)
            {
                for (uint32_t x = 0; x < passWidth; ++x)
                {
                    //uint32_t index = rowStart + x * bytesPerPixel;
                    uint16_t r = 0;
                    uint16_t g = 0;
                    uint16_t b = 0;
                    uint16_t a = 0;
                    uint8_t c = 0;
                    if (x != 0)
                    {
                        for (; c < bytesPerPixel; ++c)
                        {
                            uncompressedData[index + c] += uncompressedData[index + c - bytesPerPixel];
                        }
                    }

                    for (int k = 0; k < bytesPerChannel; ++k)
                    {
                        r = (r << 8) | (uncompressedData[index + k]);
                        g = (g << 8) | (uncompressedData[index + bytesPerChannel + k]);
                        b = (b << 8) | uncompressedData[index + 2 * bytesPerChannel + k];
                        channels == 4 ? 
                            a = (a << 8) | uncompressedData[index + 3 * bytesPerChannel + k] :
                            a = (1U << bitDepth) - 1;
                        if(Transparency.present && Pixel(r,g,b,a) == color)a = 0;
                    }
                    index += channels * bytesPerChannel;


                    if (bitDepth == 8)
                    {
                        r = (float(r) / 255.0f) * 65535.0f;
                        g = (float(g) / 255.0f) * 65535.0f;
                        b = (float(b) / 255.0f) * 65535.0f;
                        a = (float(a) / 255.0f) * 65535.0f;
                    }
                    pixels[ (startY[pass] + y * stepY[pass]) * width + startX[pass] + x * stepX[pass] ] = Pixel(r,g,b,a);
                    continue;
                }
            }
            else if (filterType == (uint32_t)FilterType::UP)
            {
                for (uint32_t x = 0; x < passWidth; ++x)
                {
                    //uint32_t index = rowStart + x * bytesPerPixel;
                    uint16_t r = 0;
                    uint16_t g = 0;
                    uint16_t b = 0;
                    uint16_t a = 0;
                    uint8_t c = 0;

                    if (y != 0)
                    {
                        for (; c < bytesPerPixel; ++c)
                        {
                            uncompressedData[index + c] += uncompressedData[index + c - scanLineSize];
                        }
                    }

                    for (int k = 0; k < bytesPerChannel; ++k)
                    {
                        r = (r << 8) | (uncompressedData[index + k]);
                        g = (g << 8) | (uncompressedData[index + bytesPerChannel + k]);
                        b = (b << 8) | uncompressedData[index + 2 * bytesPerChannel + k];
                        channels == 4 ? 
                            a = (a << 8) | uncompressedData[index + 3 * bytesPerChannel + k] :
                            a = (1U << bitDepth) - 1;
                        if(Transparency.present && Pixel(r,g,b,a) == color)a = 0;
                    }
                    index += channels * bytesPerChannel;
                    if (bitDepth == 8)
                    {
                        r = (float(r) / 255.0f) * 65535.0f;
                        g = (float(g) / 255.0f) * 65535.0f;
                        b = (float(b) / 255.0f) * 65535.0f;
                        a = (float(a) / 255.0f) * 65535.0f;
                    }
                    pixels[ (startY[pass] + y * stepY[pass]) * width + startX[pass] + x * stepX[pass] ] = Pixel(r,g,b,a);
                    continue;
                }
            }
            else if (filterType == (uint32_t)FilterType::AVERAGE)
            {
                for (uint32_t x = 0; x < passWidth; ++x)
                {
                    //uint32_t index = rowStart + x * bytesPerPixel;
                    uint16_t r = 0;
                    uint16_t g = 0;
                    uint16_t b = 0;
                    uint16_t a = 0;

                    for (int c = 0; c < bytesPerPixel; ++c)
                    {
                        uint16_t up = 0;
                        uint16_t left = 0;
                        if (x != 0)
                            left = uncompressedData[index + c - bytesPerPixel];
                        if (y != 0)
                            up = uncompressedData[index + c - scanLineSize];
                        uint16_t average = std::floor(float(up + left) / 2);
                        average %= 256;
                        uncompressedData[index + c] += average;
                    }

                    for (int k = 0; k < bytesPerChannel; ++k)
                    {
                        r = (r << 8) | (uncompressedData[index + k]);
                        g = (g << 8) | (uncompressedData[index + bytesPerChannel + k]);
                        b = (b << 8) | uncompressedData[index + 2 * bytesPerChannel + k];
                        channels == 4 ? 
                            a = (a << 8) | uncompressedData[index + 3 * bytesPerChannel + k] :
                            a = (1U << bitDepth) - 1;
                        if(Transparency.present && Pixel(r,g,b,a) == color)a = 0;
                    }
                    index += channels * bytesPerChannel;
                    if (bitDepth == 8)
                    {
                        r = (float(r) / 255.0f) * 65535.0f;
                        g = (float(g) / 255.0f) * 65535.0f;
                        b = (float(b) / 255.0f) * 65535.0f;
                        a = (float(a) / 255.0f) * 65535.0f;
                    }
                    pixels[ (startY[pass] + y * stepY[pass]) * width + startX[pass] + x * stepX[pass] ] = Pixel(r,g,b,a);
                }
            }
            else if (filterType == (uint32_t)FilterType::PAETH)
            {
                for (uint32_t x = 0; x < passWidth; ++x)
                {
                    //uint32_t index = rowStart + x * bytesPerPixel;
                    uint16_t r = 0;
                    uint16_t g = 0;
                    uint16_t b = 0;
                    uint16_t a = 0;

                    for (int c = 0; c < bytesPerPixel; ++c)
                    {
                        uint16_t left = 0;
                        uint16_t up = 0;
                        uint16_t up_left = 0;
                        if (x != 0)
                            left = uncompressedData[index + c - bytesPerPixel];
                        if (y != 0)
                            up = uncompressedData[index + c - scanLineSize];
                        if (x != 0 && y != 0)
                            up_left = uncompressedData[index + c - bytesPerPixel - scanLineSize];
                        uncompressedData[index + c] += PaethPredictor(left, up, up_left);
                    }

                    for (int k = 0; k < bytesPerChannel; ++k)
                    {
                        r = (r << 8) | (uncompressedData[index + k]);
                        g = (g << 8) | (uncompressedData[index + bytesPerChannel + k]);
                        b = (b << 8) | uncompressedData[index + 2 * bytesPerChannel + k];
                        channels == 4 ? 
                            a = (a << 8) | uncompressedData[index + 3 * bytesPerChannel + k] :
                            a = (1U << bitDepth) - 1;
                        if(Transparency.present && Pixel(r,g,b,a) == color)a = 0;
                    }
                    index += channels * bytesPerChannel;
                    if (bitDepth == 8)
                    {
                        r = (float(r) / 255.0f) * 65535.0f;
                        g = (float(g) / 255.0f) * 65535.0f;
                        b = (float(b) / 255.0f) * 65535.0f;
                        a = (float(a) / 255.0f) * 65535.0f;
                    }
                    pixels[ (startY[pass] + y * stepY[pass]) * width + startX[pass] + x * stepX[pass] ] = Pixel(r,g,b,a);
                }
            }
            else
                throw(std::runtime_error("Unsupported filter type " + std::to_string(filterType)));
        }
    }
}

void PNGReader::ColorTypeGrayscale(uint8_t channels, uint8_t bitDepth,bool unfilter, bool interlaced)
{
    uint16_t color = 0;
    if(Transparency.present)
    {
        color = (color | Transparency.entries[1]) | (color | ((uint16_t)Transparency.entries[0] << 8));
    }
    if (bitDepth == 1 || bitDepth == 2 || bitDepth == 4)
    {
        uint8_t mask;
        switch (bitDepth)
        {
        case 1:
            mask = 1;
            break;
        case 2:
            mask = 3;
            break;
        case 4:
            mask = 15;
            break;
        }
        
        
        uint8_t pixelsPerByte = 8 / (channels * bitDepth);
        uint32_t index_byte = 0;

        for(size_t pass = 0; pass < 7; ++pass)
        {
            size_t passHeight, passWidth;
            if(width < startX[pass]) passWidth = 0;
            else passWidth = (size_t)std::ceil( (float)(width - startX[pass])/(float)stepX[pass] );
            if(height < startY[pass]) passHeight = 0;
            else passHeight = (size_t)std::ceil( (float)(height - startY[pass])/(float)stepY[pass] );
            if(!interlaced)
            {
                pass = 7;
                passWidth = width;
                passHeight = height;
            } 
            if(passWidth == 0 || passHeight == 0) continue;
            uint32_t scanLineSize = std::ceil(float(passWidth) / float(pixelsPerByte)) + 1;
            int offset = scanLineSize - passWidth / pixelsPerByte - 1;
            uint8_t padding = 0;
            if (offset)
                padding = (passWidth * bitDepth) % 8;
            

            uint32_t index = 0;

            for (uint32_t y = 0; y < passHeight; ++y)
            {
                index = (startY[pass] + y * stepY[pass]) * width + startX[pass]; 
                uint32_t filterType = uncompressedData[index_byte++];
                //uint32_t rowStart = y * scanLineSize + 1;
                if(!unfilter) filterType = (uint32_t)FilterType::NONE;
                if (filterType == (uint32_t)FilterType::NONE)
                {
                    uint8_t value = 0;
                    for (uint32_t x = 0; x < scanLineSize - 1 - offset; ++x)
                    {
                        //index = (startY[pass] + y * stepY[pass]) * width + startX[pass] + (x * pixelsPerByte) * stepX[pass]; 
                        for (int k = 0; k < pixelsPerByte; ++k)
                        {
                            uint8_t shift = 8 - (k + 1) * bitDepth;
                            value |= ((uncompressedData[index_byte] >> shift) & mask);
                            uint16_t alpha = (1 << bitDepth) - 1;
                            if(Transparency.present && value == color)alpha = 0;
                            Pixel pix(value, value, value, alpha);
                            pixels[ index ] = MapToPixel(pix,bitDepth);
                            index += stepX[pass]; 
                            //pixels.emplace_back(MapToPixel(pix, bitDepth));
                            value = 0;
                        }
                        ++index_byte;
                    }
                    if (padding)
                    {
                        uint8_t count = padding / bitDepth;
                        int i = 0;
                        while (i < count)
                        {
                            uint8_t shift = 8 - (i + 1) * bitDepth;
                            value |= ((uncompressedData[index_byte] >> shift) & mask);
                            uint16_t alpha = (1 << bitDepth) - 1;
                            //uint16_t alpha = 65535;
                            if(Transparency.present && value == color)alpha = 0;
                            Pixel pix(value, value, value, alpha);
                            pixels[ index ] = MapToPixel(pix,bitDepth);
                            //pixels.emplace_back(MapToPixel(pix, bitDepth));
                            value = 0;
                            index += stepX[pass];
                            i++;
                        }
                        ++index_byte;
                    }
                }
                if (filterType == (uint32_t)FilterType::SUB)
                {
                    uint8_t value = 0;
                    for (uint32_t x = 0; x < scanLineSize - 1 - offset; ++x)
                    {
                        if (x > 0)
                        {
                            uncompressedData[index_byte] += uncompressedData[index_byte - 1];
                        }
                        //index = (startY[pass] + y * stepY[pass]) * width + startX[pass] + (x * pixelsPerByte) * stepX[pass]; 
                        for (int k = 0; k < pixelsPerByte; ++k)
                        {
                            uint8_t shift = 8 - (k + 1) * bitDepth;
                            value |= ((uncompressedData[index_byte] >> shift) & mask);
                            uint16_t alpha = (1 << bitDepth) - 1;
                            //uint16_t alpha = 65535;
                            if(Transparency.present && value == color)alpha = 0;
                            Pixel pix(value, value, value, alpha);
                            pixels[ index ] = MapToPixel(pix,bitDepth);
                            //pixels.emplace_back(MapToPixel(pix, bitDepth));
                            value = 0;
                            index += stepX[pass];
                        }
                        ++index_byte;
                    }
                    if (padding)
                    {

                        uncompressedData[index_byte] += uncompressedData[index_byte - 1];
                        uint8_t count = padding / bitDepth;
                        int i = 0;
                        while (i < count)
                        {
                            uint8_t shift = 8 - (i + 1) * bitDepth;
                            value |= ((uncompressedData[index_byte] >> shift) & mask);
                            uint16_t alpha = (1 << bitDepth) - 1;
                            //uint16_t alpha = 65535;
                            if(Transparency.present && value == color)alpha = 0;
                            Pixel pix(value, value, value, alpha);
                            pixels[ index ] = MapToPixel(pix,bitDepth);
                            //pixels.emplace_back(MapToPixel(pix, bitDepth));
                            value = 0;
                            index += stepX[pass];
                            i++;
                        }
                        ++index_byte;
                    }
                }
                if (filterType == (uint32_t)FilterType::UP)
                {
                    uint8_t value = 0;
                    for (uint32_t x = 0; x < scanLineSize - 1 - offset; ++x)
                    {
                        if (y > 0)
                        {
                            uncompressedData[index_byte] += uncompressedData[index_byte - scanLineSize];
                        }
                        //index = (startY[pass] + y * stepY[pass]) * width + startX[pass] + (x * pixelsPerByte) * stepX[pass]; 
                        for (int k = 0; k < pixelsPerByte; ++k)
                        {
                            uint8_t shift = 8 - (k + 1) * bitDepth;
                            value |= ((uncompressedData[index_byte] >> shift) & mask);
                            uint16_t alpha = (1 << bitDepth) - 1;
                            //uint16_t alpha = 65535;
                            if(Transparency.present && value == color)alpha = 0;
                            Pixel pix(value, value, value, alpha);
                            pixels[ index ] = MapToPixel(pix,bitDepth);
                            //pixels.emplace_back(MapToPixel(pix, bitDepth));
                            value = 0;
                            index += stepX[pass];
                        }
                        ++index_byte;
                    }
                    if (padding)
                    {
                        if (y > 0)
                            uncompressedData[index_byte] += uncompressedData[index_byte - scanLineSize];
                        uint8_t count = padding / bitDepth;
                        int i = 0;
                        while (i < count)
                        {
                            uint8_t shift = 8 - (i + 1) * bitDepth;
                            value |= ((uncompressedData[index_byte] >> shift) & mask);
                            uint16_t alpha = (1 << bitDepth) - 1;
                            //uint16_t alpha = 65535;
                            if(Transparency.present && value == color)alpha = 0;
                            Pixel pix(value, value, value, alpha);
                            pixels[ index ] = MapToPixel(pix,bitDepth);
                            //pixels.emplace_back(MapToPixel(pix, bitDepth));
                            value = 0;
                            index += stepX[pass];
                            i++;
                        }
                        ++index_byte;
                    }
                }
                if (filterType == (uint32_t)FilterType::AVERAGE)
                {
                    uint8_t up = 0;
                    uint8_t left = 0;
                    uint8_t value = 0;
                    for (uint32_t x = 0; x < scanLineSize - 1 - offset; ++x)
                    {
                        if (y > 0)
                        {
                            up = uncompressedData[index_byte - scanLineSize];
                        }
                        if (x > 0)
                        {
                            left = uncompressedData[index_byte - 1];
                        }
                        uncompressedData[index_byte] += std::floor((left + up) / 2);
                        //index = (startY[pass] + y * stepY[pass]) * width + startX[pass] + (x * pixelsPerByte) * stepX[pass]; 
                        for (int k = 0; k < pixelsPerByte; ++k)
                        {
                            uint8_t shift = 8 - (k + 1) * bitDepth;
                            value |= ((uncompressedData[index_byte] >> shift) & mask);
                            uint16_t alpha = (1 << bitDepth) - 1;
                            //uint16_t alpha = 65535;
                            if(Transparency.present && value == color)alpha = 0;
                            Pixel pix(value, value, value, alpha);
                            pixels[ index ] = MapToPixel(pix,bitDepth);
                            //pixels.emplace_back(MapToPixel(pix, bitDepth));
                            value = 0;
                            index += stepX[pass];
                        }
                        ++index_byte;
                    }
                    if (padding)
                    {
                        if (y > 0)
                        {
                            up = uncompressedData[index_byte - scanLineSize];
                        }
                        else
                            up = 0;
                        left = uncompressedData[index_byte - 1];
                        uncompressedData[index_byte] += std::floor((left + up) / 2);
                        uint8_t count = padding / bitDepth;
                        int i = 0;
                        while (i < count)
                        {
                            uint8_t shift = 8 - (i + 1) * bitDepth;
                            value |= ((uncompressedData[index_byte] >> shift) & mask);
                            uint16_t alpha = (1 << bitDepth) - 1;
                            //uint16_t alpha = 65535;
                            if(Transparency.present && value == color)alpha = 0;
                            Pixel pix(value, value, value, alpha);
                            pixels[ index ] = MapToPixel(pix,bitDepth);
                            //pixels.emplace_back(MapToPixel(pix, bitDepth));
                            value = 0;
                            index += stepX[pass];
                            i++;
                        }
                        ++index_byte;
                    }
                }
                if (filterType == (uint32_t)FilterType::PAETH)
                {
                    uint8_t up = 0;
                    uint8_t left = 0;
                    uint8_t up_left = 0;
                    uint8_t value = 0;
                    for (uint32_t x = 0; x < scanLineSize - 1 - offset; ++x)
                    {
                        up = 0;
                        left = 0;
                        up_left = 0;
                        if (y > 0)
                        {
                            up = uncompressedData[index_byte - scanLineSize];
                        }
                        if (x > 0)
                        {
                            left = uncompressedData[index_byte - 1];
                        }
                        if (y > 0 && x > 0)
                        {
                            up_left = uncompressedData[index_byte - scanLineSize - 1];
                        }
                        uint16_t paeth = PaethPredictor(left, up, up_left);
                        paeth %= 256;
                        uncompressedData[index_byte] += paeth;
                        //index = (startY[pass] + y * stepY[pass]) * width + startX[pass] + (x * pixelsPerByte) * stepX[pass]; 
                        for (int k = 0; k < pixelsPerByte; ++k)
                        {
                            uint8_t shift = 8 - (k + 1) * bitDepth;
                            value |= ((uncompressedData[index_byte] >> shift) & mask);
                            uint16_t alpha = (1 << bitDepth) - 1;
                            //uint16_t alpha = 65535;
                            if(Transparency.present && value == color)alpha = 0;
                            Pixel pix(value, value, value, alpha);
                            pixels[ index ] = MapToPixel(pix,bitDepth);
                            //pixels.emplace_back(MapToPixel(pix, bitDepth));
                            index += stepX[pass];
                            value = 0;
                        }
                        ++index_byte;
                    }
                    if (padding)
                    {
                        if (y > 0)
                        {
                            up = uncompressedData[index_byte - scanLineSize];
                            up_left = uncompressedData[index_byte - scanLineSize - 1];
                        }
                        else
                        {
                            up = 0;
                            up_left = 0;
                        }
                        left = uncompressedData[index_byte - 1];
                        uint16_t paeth = PaethPredictor(left, up, up_left);
                        paeth %= 256;
                        uncompressedData[index_byte] += paeth;
                        uint8_t count = padding / bitDepth;
                        int i = 0;
                        while (i < count)
                        {
                            uint8_t shift = 8 - (i + 1) * bitDepth;
                            value |= ((uncompressedData[index_byte] >> shift) & mask);
                            uint16_t alpha = (1 << bitDepth) - 1;
                            //uint16_t alpha = 65535;
                            if(Transparency.present && value == color)alpha = 0;
                            Pixel pix(value, value, value, alpha);
                            pixels[ index ] = MapToPixel(pix,bitDepth);
                            //pixels.emplace_back(MapToPixel(pix, bitDepth));
                            value = 0;
                            index += stepX[pass];
                            i++;
                        }
                        ++index_byte;
                    }
                }
            }
        }
    }
    else if (bitDepth == 8 || bitDepth == 16)
    {
        unsigned int bytesPerPixel = (channels * bitDepth) / 8;
        unsigned int bytesPerChannel = bytesPerPixel / channels;
        

        uint32_t index = 0;

        for(size_t pass = 0; pass < 7; ++pass)
        {
            size_t passHeight, passWidth;
            if(width < startX[pass]) passWidth = 0;
            else passWidth = (size_t)std::ceil( (float)(width - startX[pass])/(float)stepX[pass] );
            if(height < startY[pass]) passHeight = 0;
            else passHeight = (size_t)std::ceil( (float)(height - startY[pass])/(float)stepY[pass] );
            if(!interlaced)
            {
                pass = 7;
                passWidth = width;
                passHeight = height;
            } 
            if(passWidth == 0 || passHeight == 0) continue;
            //size_t bytesPerPixel = channels * bitDepth / 8;
            size_t scanLineSize = passWidth * bytesPerPixel + 1; 
            

            for (uint32_t y = 0; y < passHeight; ++y)
            {
                uint8_t filterType = uncompressedData[index++];
                //uint32_t rowStart = y * scanlineSize + 1;
                if(!unfilter) filterType = (uint32_t)FilterType::NONE;

                if (filterType == (uint32_t)FilterType::NONE)
                {
                    for (uint32_t x = 0; x < passWidth; ++x)
                    {
                        //uint32_t index = rowStart + x * bytesPerPixel;
                        uint16_t v = 0;
                        uint16_t a = 0;

                        for (int k = 0; k < bytesPerChannel; ++k)
                        {
                            v = (v << 8) | (uncompressedData[index + k]);
                            channels == 2 ? 
                                a = (a << 8) | uncompressedData[index + bytesPerChannel + k] : 
                                a = (1U << bitDepth) - 1;
                            if(Transparency.present && v == color)a = 0;
                        }
                        index += channels * bytesPerChannel;
                        if (bitDepth == 8)
                        {
                            v = (float(v) / 255.0f) * 65535.0f;
                            a = (float(a) / 255.0f) * 65535.0f;
                        }
                        pixels[ (startY[pass] + y * stepY[pass]) * width + startX[pass] + x * stepX[pass] ] = Pixel(v,v,v,a);
                    }
                }
                else if (filterType == (uint32_t)FilterType::SUB)
                {
                    for (uint32_t x = 0; x < passWidth; ++x)
                    {
                        uint16_t v = 0;
                        uint16_t a = 0;
                        uint8_t c = 0;
                        if (x != 0)
                        {
                            for (; c < bytesPerPixel; ++c)
                            {
                                uncompressedData[index + c] += uncompressedData[index + c - bytesPerPixel];
                            }
                        }

                        for (int k = 0; k < bytesPerChannel; ++k)
                        {
                            v = (v << 8) | (uncompressedData[index + k]);
                            channels == 2 ? 
                                a = (a << 8) | uncompressedData[index + bytesPerChannel + k] : 
                                a = (1U << bitDepth) - 1;
                            if(Transparency.present && v == color)a = 0;
                        }
                        index += channels * bytesPerChannel;


                        if (bitDepth == 8)
                        {
                            v = (float(v) / 255.0f) * 65535.0f;
                            a = (float(a) / 255.0f) * 65535.0f;
                        }
                        pixels[ (startY[pass] + y * stepY[pass]) * width + startX[pass] + x * stepX[pass] ] = Pixel(v,v,v,a);
                        continue;
                    }
                }
                else if (filterType == (uint32_t)FilterType::UP)
                {
                    for (uint32_t x = 0; x < passWidth; ++x)
                    {
                        //uint32_t index = rowStart + x * bytesPerPixel;
                        uint16_t v = 0;
                        uint16_t a = 0;
                        uint8_t c = 0;

                        if (y != 0)
                        {
                            for (; c < bytesPerPixel; ++c)
                            {
                                uncompressedData[index + c] += uncompressedData[index + c - scanLineSize];
                            }
                        }

                        for (int k = 0; k < bytesPerChannel; ++k)
                        {
                            v = (v << 8) | (uncompressedData[index + k]);
                            channels == 2 ? 
                                a = (a << 8) | uncompressedData[index + bytesPerChannel + k] : 
                                a = (1U << bitDepth) - 1;
                            if(Transparency.present && v == color)a = 0;
                        }
                        index += channels * bytesPerChannel;
                        if (bitDepth == 8)
                        {
                            v = (float(v) / 255.0f) * 65535.0f;
                            a = (float(a) / 255.0f) * 65535.0f;
                        }
                        pixels[ (startY[pass] + y * stepY[pass]) * width + startX[pass] + x * stepX[pass] ] = Pixel(v,v,v,a);
                        continue;
                    }
                }
                else if (filterType == (uint32_t)FilterType::AVERAGE)
                {
                    for (uint32_t x = 0; x < passWidth; ++x)
                    {
                        //uint32_t index = rowStart + x * bytesPerPixel;
                        uint16_t v = 0;
                        uint16_t a = 0;

                        for (int c = 0; c < bytesPerPixel; ++c)
                        {
                            uint16_t up = 0;
                            uint16_t left = 0;
                            if (x != 0)
                                left = uncompressedData[index + c - bytesPerPixel];
                            if (y != 0)
                                up = uncompressedData[index + c - scanLineSize];
                            uint16_t average = std::floor(float(up + left) / 2);
                            average %= 256;
                            uncompressedData[index + c] += average;
                        }

                        for (int k = 0; k < bytesPerChannel; ++k)
                        {
                            v = (v << 8) | (uncompressedData[index + k]);
                            channels == 2 ? 
                                a = (a << 8) | uncompressedData[index + bytesPerChannel + k] : 
                                a = (1U << bitDepth) - 1;
                            if(Transparency.present && v == color)a = 0;
                        }
                        index += channels * bytesPerChannel;
                        if (bitDepth == 8)
                        {
                            v = (float(v) / 255.0f) * 65535.0f;
                            a = (float(a) / 255.0f) * 65535.0f;
                        }
                        pixels[ (startY[pass] + y * stepY[pass]) * width + startX[pass] + x * stepX[pass] ] = Pixel(v,v,v,a);
                    }
                }
                else if (filterType == (uint32_t)FilterType::PAETH)
                {
                    for (uint32_t x = 0; x < passWidth; ++x)
                    {
                        uint16_t v = 0;
                        uint16_t a = 0;

                        for (int c = 0; c < bytesPerPixel; ++c)
                        {
                            uint16_t left = 0;
                            uint16_t up = 0;
                            uint16_t up_left = 0;
                            if (x != 0)
                                left = uncompressedData[index + c - bytesPerPixel];
                            if (y != 0)
                                up = uncompressedData[index + c - scanLineSize];
                            if (x != 0 && y != 0)
                                up_left = uncompressedData[index + c - bytesPerPixel - scanLineSize];
                            uncompressedData[index + c] += PaethPredictor(left, up, up_left);
                        }

                        for (int k = 0; k < bytesPerChannel; ++k)
                        {
                            v = (v << 8) | (uncompressedData[index + k]);
                            channels == 2 ? 
                                a = (a << 8) | uncompressedData[index + bytesPerChannel + k] : 
                                a = (1U << bitDepth) - 1;
                            if(Transparency.present && v == color)a = 0;
                        }
                        index += channels * bytesPerChannel;
                        if (bitDepth == 8)
                        {
                            v = (float(v) / 255.0f) * 65535.0f;
                            a = (float(a) / 255.0f) * 65535.0f;
                        }
                        pixels[ (startY[pass] + y * stepY[pass]) * width + startX[pass] + x * stepX[pass] ] = Pixel(v,v,v,a);
                    }
                }
                else
                    throw(std::runtime_error("Unsupported filter type " + std::to_string(filterType)));
            }
        }
        
    }
    else throw(std::runtime_error( "Incorrect bit depth!" ));
}

void PNGReader::ColorTypePlt(uint8_t channels, uint8_t bitDepth,bool unfilter, bool interlaced)
{
    uint8_t mask;
    switch (bitDepth)
    {
        case 1:
        mask = 1;
        break;
        case 2:
        mask = 3;
        break;
        case 4:
        mask = 15;
        break;
        case 8:
        mask = 255;
        break;
        default:
        throw(std::runtime_error("Incorrect bitDepth!!!"));
    }
    uint8_t pixelsPerByte = 8 / (channels * bitDepth);
    uint32_t index_byte = 0;

    for(size_t pass = 0; pass < 7; ++pass)
    {
        size_t passHeight, passWidth;
        if(width < startX[pass]){
            passWidth = 0;
        }
        else passWidth = (size_t)std::ceil( (float)(width - startX[pass])/(float)stepX[pass] );
        if(height < startY[pass]){ 
            passHeight = 0;
        }
        else passHeight = (size_t)std::ceil( (float)(height - startY[pass])/(float)stepY[pass] );
        if(passWidth == 0 || passHeight == 0) continue;
        if(!interlaced)
        {
            pass = 7;
            passWidth = width;
            passHeight = height;
        } 

        //size_t bytesPerPixel = channels * bitDepth / 8;
        //size_t scanLineSize = passWidth / pixelsPerByte + 1; 
        uint32_t scanLineSize = std::ceil(float(passWidth) / float(pixelsPerByte)) + 1;
        int offset = scanLineSize - passWidth / pixelsPerByte - 1;
        uint8_t padding = 0;
        if (offset)
            padding = (passWidth * bitDepth) % 8;
         
    

    for (int y = 0; y < passHeight; ++y)
    {
        size_t index = 0;
        index = (startY[pass] + y * stepY[pass]) * width + startX[pass];
        uint32_t filterType = uncompressedData[index_byte++];
        uint32_t rowStart = y * scanLineSize + 1;
        if(!unfilter) filterType = 0;
        if (filterType == (uint32_t)FilterType::NONE)
        {
            uint8_t value = 0;
            for (uint32_t x = 0; x < scanLineSize - 1 - offset; ++x)
            {
                //index += (x * pixelsPerByte) * stepX[pass]; 
                for (int k = 0; k < pixelsPerByte; ++k)
                {
                    uint8_t shift = 8 - (k + 1) * bitDepth;
                    value |= ((uncompressedData[index_byte] >> shift) & mask);
                    uint8_t r = Palette.entries[value * 3];
                    uint8_t g = Palette.entries[value * 3 + 1];
                    uint8_t b = Palette.entries[value * 3 + 2];
                    uint16_t a = 255;
                    Pixel pix(r,g,b,a);
                    pixels[ index ] = MapToPixel(pix,8);
                    //pixels.emplace_back(MapToPixel(pix, 8));
                    if(Transparency.present && value < Transparency.size)
                    {
                        a = Transparency.entries[value];
                        //std::cout<< "Alpha: " << (int) a << std::endl;
                        a = ((float)a / 255.0f) * 65535;
                        pixels[ index ].SetAlpha(a);
                    }
                    value = 0;
                    index += stepX[pass];
                }
                ++index_byte;
            }
            if (padding)
            {
                uint8_t count = padding / bitDepth;
                int i = 0;
                while (i < count)
                {
                    uint8_t shift = 8 - (i + 1) * bitDepth;
                    value |= ((uncompressedData[index_byte] >> shift) & mask);
                    uint8_t r = Palette.entries[value * 3];
                    uint8_t g = Palette.entries[value * 3 + 1];
                    uint8_t b = Palette.entries[value * 3 + 2];
                    uint16_t a = 255;                    
                    Pixel pix(r,g,b,a);
                    pixels[index] = MapToPixel(pix, 8);
                    if(Transparency.present && value < Transparency.size)                    
                    {
                        a = Transparency.entries[value];
                        a = ((float)a / 255.0f) * 65535;
                        pixels[index].SetAlpha(a);
                    }
                    value = 0;
                    index += stepX[pass];
                    i++;
                }
                ++index_byte;
            }
        }
        else if(filterType == (uint32_t)FilterType::SUB)
        {
            uint8_t value = 0;
            for (uint32_t x = 0; x < scanLineSize - 1 - offset; ++x)
            {
                if (x > 0)
                {
                    uncompressedData[index_byte] += uncompressedData[index_byte - 1];
                }
                //index = (startY[pass] + y * stepY[pass]) * width + startX[pass] + (x * pixelsPerByte) * stepX[pass]; 
                for (int k = 0; k < pixelsPerByte; ++k)
                {
                    uint8_t shift = 8 - (k + 1) * bitDepth;
                    value |= ((uncompressedData[index_byte] >> shift) & mask);
                    uint8_t r = Palette.entries[value * 3];
                    uint8_t g = Palette.entries[value * 3 + 1];
                    uint8_t b = Palette.entries[value * 3 + 2];
                    uint16_t a = 255;
                    Pixel pix(r,g,b,a);
                    pixels[ index ] = MapToPixel(pix,8);
                    //pixels.emplace_back(MapToPixel(pix, 8));
                    if(Transparency.present && value < Transparency.size)
                    {
                        a = Transparency.entries[value];
                        a = ((float)a / 255.0f) * 65535;
                        pixels[index].SetAlpha(a);
                    }
                    value = 0;
                    index += stepX[pass];
                }
                ++index_byte;
            }
            if (padding)
            {
                uint8_t count = padding / bitDepth;
                int i = 0;
                while (i < count)
                {
                    uint8_t shift = 8 - (i + 1) * bitDepth;
                    value |= ((uncompressedData[index_byte] >> shift) & mask);
                    uint8_t r = Palette.entries[value * 3];
                    uint8_t g = Palette.entries[value * 3 + 1];
                    uint8_t b = Palette.entries[value * 3 + 2];
                    uint16_t a = 255;                    
                    Pixel pix(r,g,b,a);
                    pixels[index] = MapToPixel(pix, 8);
                    //pixels.emplace_back(MapToPixel(pix, 8));
                    if(Transparency.present && value < Transparency.size)
                    {
                        a = Transparency.entries[value];
                        a = ((float)a / 255.0f) * 65535;
                        pixels[index].SetAlpha(a);
                    }
                    value = 0;
                    index += stepX[pass];
                    i++;
                }
                ++index_byte;
            }
        }
        else if (filterType == (uint32_t)FilterType::UP)
        {
            uint8_t value = 0;
            for (uint32_t x = 0; x < scanLineSize - 1 - offset; ++x)
            {
                if (y > 0)
                {
                    uncompressedData[index_byte] += uncompressedData[index_byte - scanLineSize];
                }
                //index = (startY[pass] + y * stepY[pass]) * width + startX[pass] + (x * pixelsPerByte) * stepX[pass]; 
                for (int k = 0; k < pixelsPerByte; ++k)
                {
                    uint8_t shift = 8 - (k + 1) * bitDepth;
                    value |= ((uncompressedData[rowStart + x] >> shift) & mask);
                    uint8_t r = Palette.entries[value * 3];
                    uint8_t g = Palette.entries[value * 3 + 1];
                    uint8_t b = Palette.entries[value * 3 + 2];
                    uint16_t a = 255;
                    Pixel pix(r,g,b,a);
                    pixels[ index ] = MapToPixel(pix,8);
                    //pixels.emplace_back(MapToPixel(pix, 8));
                    if(Transparency.present && value < Transparency.size)
                    {
                        a = Transparency.entries[value];
                        a = ((float)a / 255.0f) * 65535;
                        pixels[index].SetAlpha(a);
                    }
                    value = 0;
                    index += stepX[pass];
                }
                ++index_byte;
            }
            if (padding)
            {
                uint8_t count = padding / bitDepth;
                int i = 0;
                while (i < count)
                {
                    uint8_t shift = 8 - (i + 1) * bitDepth;
                    value |= ((uncompressedData[index_byte] >> shift) & mask);
                    uint8_t r = Palette.entries[value * 3];
                    uint8_t g = Palette.entries[value * 3 + 1];
                    uint8_t b = Palette.entries[value * 3 + 2];
                    uint16_t a = 255;                    
                    Pixel pix(r,g,b,a);
                    pixels[ index ] = MapToPixel(pix,8);
                    //pixels.emplace_back(MapToPixel(pix, 8));
                    if(Transparency.present && value < Transparency.size)
                    {
                        a = Transparency.entries[value];
                        a = ((float)a / 255.0f) * 65535;
                        pixels[index].SetAlpha(a);
                    }
                    value = 0;
                    index += stepX[pass];
                    i++;
                }
                ++index_byte;
            }
        }
        else if(filterType == (uint32_t)FilterType::AVERAGE)
        {
            uint8_t value = 0;
            uint8_t up = 0;
            uint8_t left = 0;
            for (uint32_t x = 0; x < scanLineSize - 1 - offset; ++x)
            {
                if(x > 0)
                {
                    left = uncompressedData[index_byte - 1];
                }
                if(y > 0)
                {
                    up = uncompressedData[index_byte - scanLineSize];
                }
                uncompressedData[index_byte] += std::floor((left + up) / 2);
                //index = (startY[pass] + y * stepY[pass]) * width + startX[pass] + (x * pixelsPerByte) * stepX[pass]; 
                for (int k = 0; k < pixelsPerByte; ++k)
                {
  
                    uint8_t shift = 8 - (k + 1) * bitDepth;
                    value |= ((uncompressedData[index_byte] >> shift) & mask);
                    uint8_t r = Palette.entries[value * 3];
                    uint8_t g = Palette.entries[value * 3 + 1];
                    uint8_t b = Palette.entries[value * 3 + 2];
                    uint16_t a = 255;
                    Pixel pix(r,g,b,a);
                    pixels[ index ] = MapToPixel(pix,8);
                    //pixels.emplace_back(MapToPixel(pix, 8));
                    if(Transparency.present && value < Transparency.size)
                    {
                        a = Transparency.entries[value];
                        a = ((float)a / 255.0f) * 65535;
                        pixels[index].SetAlpha(a);
                    }
                    value = 0;
                    index += stepX[pass];
                }
                ++index_byte;
            }
            if (padding)
            {
                uint8_t count = padding / bitDepth;
                int i = 0;
                while (i < count)
                {
                    uint8_t shift = 8 - (i + 1) * bitDepth;
                    value |= ((uncompressedData[index_byte] >> shift) & mask);
                    uint8_t r = Palette.entries[value * 3];
                    uint8_t g = Palette.entries[value * 3 + 1];
                    uint8_t b = Palette.entries[value * 3 + 2];
                    uint16_t a = 255;                    
                    Pixel pix(r,g,b,a);
                    pixels[ index ] = MapToPixel(pix,8);
                    //pixels.emplace_back(MapToPixel(pix, 8));
                    if(Transparency.present && value < Transparency.size)
                    {
                        a = Transparency.entries[value];
                        a = ((float)a / 255.0f) * 65535;
                        pixels[index].SetAlpha(a);
                    }
                    value = 0;
                    index += stepX[pass];
                    i++;
                }
                ++index_byte;
            }
        }
        else if(filterType == (uint32_t)FilterType::PAETH)
        {
            uint8_t value = 0;
            uint8_t up = 0;
            uint8_t left = 0;
            uint8_t up_left = 0;
            for (uint32_t x = 0; x < scanLineSize - 1 - offset; ++x)
            {
                if(x > 0)
                {
                    left = uncompressedData[index_byte - 1];
                }
                if(y > 0)
                {
                    up = uncompressedData[index_byte - scanLineSize];
                }
                if( x > 0 && y > 0)
                {
                    up_left = uncompressedData[index_byte - scanLineSize - 1];
                }
                uncompressedData[index_byte] += PaethPredictor(left,up,up_left);
                //index = (startY[pass] + y * stepY[pass]) * width + startX[pass] + (x * pixelsPerByte) * stepX[pass]; 
                for (int k = 0; k < pixelsPerByte; ++k)
                {
  
                    uint8_t shift = 8 - (k + 1) * bitDepth;
                    value |= ((uncompressedData[index_byte] >> shift) & mask);
                    uint8_t r = Palette.entries[value * 3];
                    uint8_t g = Palette.entries[value * 3 + 1];
                    uint8_t b = Palette.entries[value * 3 + 2];
                    uint16_t a = 255;
                    Pixel pix(r,g,b,a);
                    pixels[ index ] = MapToPixel(pix,8);
                    //pixels.emplace_back(MapToPixel(pix, 8));
                    if(Transparency.present && value < Transparency.size)
                    {
                        a = Transparency.entries[value];
                        a = ((float)a / 255.0f) * 65535;
                        pixels[index].SetAlpha(a);
                    }
                    value = 0;
                    index += stepX[pass];
                }
                ++index_byte;
            }
            if (padding)
            {
                uint8_t count = padding / bitDepth;
                int i = 0;
                while (i < count)
                {
                    uint8_t shift = 8 - (i + 1) * bitDepth;
                    value |= ((uncompressedData[index_byte] >> shift) & mask);
                    uint8_t r = Palette.entries[value * 3];
                    uint8_t g = Palette.entries[value * 3 + 1];
                    uint8_t b = Palette.entries[value * 3 + 2];
                    uint16_t a = 255;                    
                    Pixel pix(r,g,b,a);
                    pixels[ index ] = MapToPixel(pix,8);
                    //pixels.emplace_back(MapToPixel(pix, 8));
                    if(Transparency.present && value < Transparency.size)
                    {
                        a = Transparency.entries[value];
                        a = ((float)a / 255.0f) * 65535;
                        pixels[index].SetAlpha(a);
                    }
                    value = 0;
                    index += stepX[pass];
                    i++;
                }
                ++index_byte;
            }
        }
        else throw(std::runtime_error("Unsupported filter type " + std::to_string(filterType)));
    }
    }
}

PNGReader::Pixel PNGReader::MapToPixel(Pixel pix, uint8_t bitDepth)
{
    uint16_t maxValue = 65535 >> (16 - bitDepth);
    pix.SetRed((float)pix.GetRed() / (float)maxValue * 65535.0f);
    pix.SetGreen((float)pix.GetGreen() / (float)maxValue * 65535.0f);
    pix.SetBlue(float(pix.GetBlue()) / float(maxValue) * 65535.0f);
    pix.SetAlpha( (float)pix.GetAlpha() / maxValue * 65535.0f );
    return pix;
}
void PNGReader::CheckCRC32(uint32_t &accumulator, uint8_t byte) const 
{
    accumulator ^= byte;
    for(int i = 0; i < 8; ++i)
    {
        uint8_t bit = accumulator & 1;
        if(bit) accumulator = (accumulator >> 1) ^ 0xEDB88320;
        else accumulator = accumulator >> 1;
    }
}


PNGReader::Pixel::Pixel(uint16_t red, uint16_t green, uint16_t blue, uint16_t alpha)
    : red(red),
      green(green),
      blue(blue),
      alpha(alpha)
{
}

uint16_t PNGReader::Pixel::GetRed() const
{
    return red;
}

uint16_t PNGReader::Pixel::GetGreen() const
{
    return green;
}

uint16_t PNGReader::Pixel::GetBlue() const
{
    return blue;
}

uint16_t PNGReader::Pixel::GetAlpha() const
{
    return alpha;
}

void PNGReader::Pixel::SetRed(uint16_t red)
{
    this->red = red;
}

void PNGReader::Pixel::SetGreen(uint16_t green)
{
    this->green = green;
}

void PNGReader::Pixel::SetBlue(uint16_t blue)
{
    this->blue = blue;
}

void PNGReader::Pixel::SetAlpha(uint16_t alpha)
{
    this->alpha = alpha;
}

bool PNGReader::Pixel::operator==(const Pixel &rhs) const
{
    return red == rhs.red &&
           green == rhs.green &&
           blue == rhs.blue;
}

bool PNGReader::Pixel::operator<(const Pixel &rhs) const
{
    uint32_t left = red + green + blue;
    uint32_t right = rhs.red + rhs.green + rhs.blue;
    return left < right;
}

bool PNGReader::Pixel::operator>(const Pixel &rhs) const
{
    return !(*this < rhs);
}
PNGReader::PNGReader(PNGReader &&rhs) noexcept 
    :
    width(rhs.width),
    height(rhs.height),
    fileName(std::move(rhs.fileName))
{
   pixels = std::move(rhs.pixels); 
   if(rhs.Palette.present)
   {
       Palette.present = true;
       Palette.size = rhs.Palette.size;
       Palette.entries = rhs.Palette.entries;
       rhs.Palette.size = 0;
       rhs.Palette.present = false;
       rhs.Palette.entries = nullptr;
   }
   if(rhs.Transparency.present)
   {
       Transparency.present = true;
       Transparency.size = rhs.Transparency.size;
       Transparency.entries = rhs.Transparency.entries;
       rhs.Transparency.present = false;
       rhs.Transparency.size = 0;
       rhs.Transparency.entries = nullptr;
   }
}
PNGReader &PNGReader::operator=(PNGReader &&rhs) noexcept 
{ 
    width = rhs.width;
    height = rhs.height;
    fileName = std::move(rhs.fileName);
    pixels.clear();
    pixels.resize(rhs.pixels.size());
    pixels = std::move(rhs.pixels);
    delete[] Transparency.entries;
    Transparency.entries = nullptr;
    Transparency.size = 0;
    Transparency.present = false;
    delete[] Palette.entries;
    Palette.entries = nullptr;
    Palette.size = 0;
    Palette.present = false;
   if(rhs.Palette.present)
   {
       Palette.present = true;
       Palette.size = rhs.Palette.size;
       Palette.entries = rhs.Palette.entries;
       rhs.Palette.size = 0;
       rhs.Palette.present = false;
       rhs.Palette.entries = nullptr;
   }
   if(rhs.Transparency.present)
   {
       Transparency.present = true;
       Transparency.size = rhs.Transparency.size;
       Transparency.entries = rhs.Transparency.entries;
       rhs.Transparency.present = false;
       rhs.Transparency.size = 0;
       rhs.Transparency.entries = nullptr;
   }
    return *this; 
}
