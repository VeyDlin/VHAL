#pragma once
#include "FlashBootloader.h"
#include <Utilities/Crypto/Aes/Aes.h>
#include <algorithm>
#include <array>
#include <span>


// Bootloader with AES encryption support (AES-128/192/256, ECB/CBC/CTR).
// Incoming image data is decrypted before it is written to flash.
template<AesKeySize KeySize, size_t AccumBufferSize = 512>
class AesFlashBootloader : public FlashBootloader<AccumBufferSize> {
protected:
    using Base = FlashBootloader<AccumBufferSize>;

    AesMode aesMode;
    Aes<KeySize> aes;
    typename Aes<KeySize>::IV iv;           // Original Initialization Vector for CBC/CTR
    typename Aes<KeySize>::IV currentIV;    // Current IV state for CBC chaining
    std::array<uint8, AccumBufferSize> decryptionBuffer;
    uint64 ctrStreamOffset = 0;             // CTR keystream position in bytes, continuous over the whole image
    bool keyValid = false;                  // False when the key argument had the wrong size
    
    static constexpr size_t keySize = static_cast<size_t>(KeySize);


public:
    template<typename KeyRange>
    AesFlashBootloader(
        AFlash& flash,
        AesMode mode,
        const KeyRange& key,
        uint32 startAddr,
        uint32 size,
        const typename Aes<KeySize>::IV& initVector = {}
    ) :
        Base(flash, startAddr, size),
        aesMode(mode),
        aes(MakeKey(key)),
        iv(initVector),
        currentIV(initVector),
        keyValid(IsKeySizeValid(key))
    {
        using KeyView = decltype(std::span(key));
        static_assert(
            KeyView::extent == std::dynamic_extent || KeyView::extent == keySize,
            "Key size does not match the AES key size"
        );
    }



    ~AesFlashBootloader() {
        // Clear the IV state and the decrypted data buffer.
        // AES does not wipe its round keys.
        std::fill(iv.begin(), iv.end(), 0);
        std::fill(currentIV.begin(), currentIV.end(), 0);
        std::fill(decryptionBuffer.begin(), decryptionBuffer.end(), 0);
    }



    // Methods for IV/Nonce management
    void SetIV(const typename Aes<KeySize>::IV& newIV) {
        iv = newIV;
        currentIV = newIV;  // Reset current IV for new stream
        ctrStreamOffset = 0;
        aes.SetIV(iv);
    }



    const typename Aes<KeySize>::IV& GetIV() const {
        return iv;
    }



    AesMode GetMode() const {
        return aesMode;
    }



    static constexpr AesKeySize GetKeySize() {
        return KeySize;
    }



protected:
    virtual ResultStatus OnBeforeInitialize() override {
        if (!keyValid) {
            return ResultStatus::invalidParameter;
        }

        return Base::OnBeforeInitialize();
    }


    
    virtual bool OnHasEnoughData(std::span<const uint8> buffer) const override {
        switch (aesMode) {
            case AesMode::Ecb:
            case AesMode::Cbc:
                // ECB and CBC need full 16-byte blocks
                return buffer.size() >= Aes<>::BLOCK_SIZE;
                
            case AesMode::CTR:
                // CTR can work with any amount of data
                return buffer.size() > 0;
        }
        return false;
    }



    virtual size_t OnGetRequiredBytes(std::span<const uint8> buffer) const override {
        switch (aesMode) {
            case AesMode::Ecb:
            case AesMode::Cbc:
                // Take maximum number of full blocks
                return (buffer.size() / Aes<>::BLOCK_SIZE) * Aes<>::BLOCK_SIZE;
                
            case AesMode::CTR:
                // CTR can process all data
                return buffer.size();
        }
        return 0;
    }



    // Decrypts ciphertext into decryptionBuffer. The ciphertext is left intact,
    // so a retried Write can be decrypted again.
    virtual std::span<uint8> OnDecryptData(std::span<uint8> data) override {
        if (!keyValid || data.empty() || data.size() > decryptionBuffer.size()) {
            // Return empty span on error
            return std::span<uint8>();
        }

        size_t outputSize = 0;
        
        switch (aesMode) {
            case AesMode::Ecb:
                outputSize = DecryptEcb(data);
                break;
                
            case AesMode::Cbc:
                outputSize = DecryptCbc(data);
                break;
                
            case AesMode::CTR:
                outputSize = DecryptCtr(data);
                break;
        }

        // Check that operation was successful
        if (outputSize == 0) {
            return std::span<uint8>();  // Decryption error
        }
        
        return std::span<uint8>(decryptionBuffer.data(), outputSize);
    }



    // A new image stream starts from the original IV (CBC chain restarts, CTR offset returns to 0)
    virtual void OnStreamReset() override {
        Base::OnStreamReset();
        currentIV = iv;
        ctrStreamOffset = 0;
    }



    // Ciphertext must not be read back: the flash holds plaintext after decryption
    virtual bool IsReadBackAllowed() const override {
        return false;
    }



    virtual uint8 GetCipherId() const override {
        switch (aesMode) {
            case AesMode::Ecb:
                return 1;

            case AesMode::Cbc:
                return 2;

            case AesMode::CTR:
                return 3;
        }
        return 0;
    }



    // Handles the IV of the next image, sent before Erase (or a stream reset). Refused while an erase runs, while read-out
    // protection or the access level forbids image changes, and in ECB mode, which has no IV
    virtual typename Base::BootloaderStatus OnSetInitializationVector(std::span<const uint8> initializationVector) override {
        if (this->IsBusy()) {
            return Base::BootloaderStatus::Busy;
        }

        typename Base::BootloaderStatus refusal = this->ImageChangeGate();
        if (refusal != Base::BootloaderStatus::Success) {
            return refusal;
        }

        if (aesMode == AesMode::Ecb) {
            return Base::BootloaderStatus::InvalidCommand;
        }

        if (initializationVector.size() != Aes<KeySize>::BLOCK_SIZE) {
            return Base::BootloaderStatus::InvalidParameters;
        }

        typename Aes<KeySize>::IV newIV{};
        std::copy_n(initializationVector.begin(), Aes<KeySize>::BLOCK_SIZE, newIV.begin());
        SetIV(newIV);

        // A new IV starts a new image, the same as Erase does
        this->ResetWriteStream();
        return Base::BootloaderStatus::Success;
    }



private:
    static typename Aes<KeySize>::Key MakeKey(std::span<const uint8> keyData) {
        typename Aes<KeySize>::Key key{};
        if (keyData.size() == keySize) {
            std::copy(keyData.begin(), keyData.end(), key.begin());
        }
        return key;
    }
        

        
    static bool IsKeySizeValid(std::span<const uint8> keyData) {
        return keyData.size() == keySize;
    }



    size_t DecryptEcb(std::span<uint8> data) {
        size_t blocks = data.size() / Aes<>::BLOCK_SIZE;
        size_t outputSize = blocks * Aes<>::BLOCK_SIZE;
        
        if (outputSize > decryptionBuffer.size()) {
            return 0;
        }

        // Copy data to buffer and decrypt in-place
        std::copy_n(data.begin(), outputSize, decryptionBuffer.begin());
        
        for (size_t i = 0; i < outputSize; i += Aes<>::BLOCK_SIZE) {
            std::array<uint8, Aes<>::BLOCK_SIZE> block;
            std::copy_n(decryptionBuffer.begin() + i, Aes<>::BLOCK_SIZE, block.begin());
            aes.DecryptEcb(block);
            std::copy(block.begin(), block.end(), decryptionBuffer.begin() + i);
        }
        
        return outputSize;
    }



    size_t DecryptCbc(std::span<uint8> data) {
        size_t blocks = data.size() / Aes<>::BLOCK_SIZE;
        size_t outputSize = blocks * Aes<>::BLOCK_SIZE;
        
        if (outputSize == 0 || outputSize > decryptionBuffer.size()) {
            return 0;
        }

        // Copy data to buffer 
        std::copy_n(data.begin(), outputSize, decryptionBuffer.begin());
        
        // Use current IV (which may be updated from previous call)
        aes.SetIV(currentIV);
        aes.DecryptCbc(std::span<uint8>(decryptionBuffer.data(), outputSize));
        
        // Keep the last ciphertext block of the processed part as the chain value for the next call
        std::copy_n(data.data() + (outputSize - Aes<>::BLOCK_SIZE), Aes<>::BLOCK_SIZE, currentIV.begin());
        
        return outputSize;
    }



    // CTR keystream block i is AES-ECB(IV + i), where + is a 128-bit big-endian addition
    typename Aes<KeySize>::Block MakeCounterBlock(uint64 blockIndex) const {
        typename Aes<KeySize>::Block counter{};
        std::copy(iv.begin(), iv.end(), counter.begin());

        // Add blockIndex to the big-endian counter, propagating the carry from the last byte
        uint16 carry = 0;
        for (size_t i = Aes<KeySize>::BLOCK_SIZE; i > 0; i--) {
            uint16 sum = static_cast<uint16>(static_cast<uint16>(counter[i - 1]) + static_cast<uint16>(blockIndex & 0xFF) + carry);
            counter[i - 1] = static_cast<uint8>(sum & 0xFF);
            carry = static_cast<uint16>(sum >> 8);
            blockIndex >>= 8;
        }

        return counter;
    }



    size_t DecryptCtr(std::span<uint8> data) {
        // CTR is one continuous keystream over the whole image, so the offset carries over between Write calls
        std::copy_n(data.begin(), data.size(), decryptionBuffer.begin());

        size_t processed = 0;
        while (processed < data.size()) {
            uint64 streamPosition = ctrStreamOffset + processed;
            uint64 blockIndex = streamPosition / Aes<KeySize>::BLOCK_SIZE;
            size_t blockOffset = static_cast<size_t>(streamPosition % Aes<KeySize>::BLOCK_SIZE);

            typename Aes<KeySize>::Block keystream = MakeCounterBlock(blockIndex);
            aes.EncryptEcb(keystream);

            while (blockOffset < Aes<KeySize>::BLOCK_SIZE && processed < data.size()) {
                decryptionBuffer[processed] ^= keystream[blockOffset];
                processed++;
                blockOffset++;
            }
        }

        ctrStreamOffset += data.size();
        return data.size();
    }

};


// Aliases for convenience with default buffer sizes
using Aes128FlashBootloader = AesFlashBootloader<AesKeySize::Aes128>;
using Aes192FlashBootloader = AesFlashBootloader<AesKeySize::Aes192>;
using Aes256FlashBootloader = AesFlashBootloader<AesKeySize::Aes256>;

// Aliases with configurable buffers
template<size_t AccumSize>
using Aes128FlashBootloaderCustom = AesFlashBootloader<AesKeySize::Aes128, AccumSize>;

template<size_t AccumSize>
using Aes192FlashBootloaderCustom = AesFlashBootloader<AesKeySize::Aes192, AccumSize>;

template<size_t AccumSize>
using Aes256FlashBootloaderCustom = AesFlashBootloader<AesKeySize::Aes256, AccumSize>;
