#pragma once

#include <juce_core/juce_core.h>
#include <memory>

namespace dishsoap
{
    // Disk-only export transaction. The encoder owns a forwarding stream so its
    // destructor can finish headers without destroying our ability to check the
    // final file/flush status. Close the encoder before commit(). Abandoning the
    // transaction (including cancellation) removes only its temporary file.
    class ExportFileTransaction
    {
    public:
        explicit ExportFileTransaction (const juce::File& target) : temporary (target)
        {
            if (target.getParentDirectory().createDirectory())
                output = temporary.getFile().createOutputStream();
        }

        std::unique_ptr<juce::OutputStream> createStream()
        {
            if (output == nullptr || ! output->openedOk()) return {};
            return std::make_unique<Stream> (*this);
        }

        bool commit()
        {
            if (output == nullptr || failed) return false;
            output->flush();
            const bool ok = output->getStatus().wasOk();
            output.reset();
            return ok && temporary.overwriteTargetFileWithTemporary();
        }

    private:
        struct Stream final : juce::OutputStream
        {
            explicit Stream (ExportFileTransaction& transaction) : owner (transaction) {}
            void flush() override { owner.output->flush(); }
            juce::int64 getPosition() override { return owner.output->getPosition(); }
            bool setPosition (juce::int64 position) override
            {
                const bool ok = owner.output->setPosition (position);
                owner.failed |= ! ok;
                return ok;
            }
            bool write (const void* data, size_t size) override
            {
                const bool ok = owner.output->write (data, size);
                owner.failed |= ! ok;
                return ok;
            }
            ExportFileTransaction& owner;
        };

        juce::TemporaryFile temporary;
        std::unique_ptr<juce::FileOutputStream> output;
        bool failed = false;
    };
}
