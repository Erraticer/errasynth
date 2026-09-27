#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <atomic>
#include <memory>
#include <string>
#include <thread>

// Asking a sound-generation service for a piece of audio, off the message
// thread and off the audio thread.
//
// Why this is a separate object and not a few lines in the AI page: a
// generation request is measured in seconds, sometimes tens of seconds. The AI
// page's worker thread is the one that talks to the chat model, and it holds
// the page's "still working" state while it runs - blocking there would make
// the whole conversation wait on the slowest thing in the room, and the user
// would watch a frozen dots animation instead of the answer to the question
// they actually asked. So the request gets its own thread, and the page polls
// it from its existing 15 Hz timer.
//
// The contract with the caller:
//
//   1. start(...)   hands over everything the request needs and returns at
//                   once. Calling it while a job is in flight is refused, so
//                   there is never more than one outstanding request and the
//                   state below is a single slot rather than a queue.
//   2. isRunning()  true until the worker has finished, succeeded or failed.
//   3. takeResult() on the message thread, exactly once, when isRunning() has
//                   gone false. It yields the outcome and clears the slot.
//
// Every field it touches after start() is either atomic or guarded by mutex_,
// because the page reads the state from the message thread while the worker
// writes it. The audio thread never sees this object at all.
class FxBridge
{
public:
    struct Result
    {
        bool ok = false;
        juce::String error;        // filled when ok is false
        juce::File file;           // the wav that was written
        double seconds = 0.0;      // how long the service took to answer
        int httpStatus = 0;
        juce::String note;         // anything worth telling the user or the model
    };

    FxBridge() = default;

    ~FxBridge()
    {
        // The worker outlives nothing: if a request is still in flight when the
        // page is destroyed, the thread is asked to stop and then joined. The
        // worker checks the flag between the phases it can be interrupted at,
        // and the socket read has a timeout of its own, so this terminates.
        if (worker_.joinable())
        {
            cancel_.store (true);
            worker_.join();
        }
    }

    FxBridge (const FxBridge&) = delete;
    FxBridge& operator= (const FxBridge&) = delete;

    // Set up a request. Returns false and leaves the current job alone if one
    // is already running - the caller reports that, it is not an error worth
    // throwing over.
    bool start (const juce::String& endpointBase,
                const juce::String& model,
                const juce::String& key,
                const juce::String& prompt,
                double seconds,
                const juce::File& outFile,
                juce::String& whyNot)
    {
        if (isRunning())
        {
            whyNot = "a generation is already in flight";
            return false;
        }
        if (endpointBase.trim().isEmpty())
        {
            whyNot = "no sound-generation endpoint is configured";
            return false;
        }
        if (prompt.trim().isEmpty())
        {
            whyNot = "the prompt was empty";
            return false;
        }

        // A previous run's answer must not be mistaken for this one's: clear the
        // slot before the worker can possibly write to it.
        {
            const juce::ScopedLock sl (lock_);
            result_ = Result();
            haveResult_ = false;
        }
        cancel_.store (false);
        running_.store (true);

        if (worker_.joinable())
            worker_.join();     // the previous worker has finished; reap it

        worker_ = std::thread ([this, endpointBase, model, key, prompt, seconds, outFile]
        {
            run (endpointBase, model, key, prompt, seconds, outFile);
        });
        return true;
    }

    bool isRunning() const noexcept { return running_.load(); }

    // True once the worker has finished and nobody has collected the outcome.
    bool hasResult() const
    {
        const juce::ScopedLock sl (lock_);
        return haveResult_;
    }

    // Message thread only. Clears the slot, so a second call reports nothing.
    Result takeResult()
    {
        const juce::ScopedLock sl (lock_);
        Result r = result_;
        result_ = Result();
        haveResult_ = false;
        return r;
    }

    // Ask the worker to give up. It notices between phases; a socket read that
    // is already blocked finishes or times out first. Best effort by design.
    void cancel() { cancel_.store (true); }

private:
    // ---- the request -------------------------------------------------------

    static juce::URL generationUrl (const juce::String& endpointBase)
    {
        // Accept either a base URL or the full path, the same forgiveness the
        // chat field shows. The path is the OpenAI audio-generations one; a
        // service that speaks a different dialect is out of scope for now, and
        // an explicit path is passed through untouched so that is still
        // reachable by typing it out.
        juce::String e = endpointBase.trim();
        while (e.endsWithChar ('/'))
            e = e.dropLastCharacters (1);

        if (! e.containsIgnoreCase ("/v1/") && ! e.containsIgnoreCase ("/audio/"))
        {
            if (e.endsWithIgnoreCase ("/v1"))
                e += "/audio/generations";
            else
                e += "/v1/audio/generations";
        }
        return juce::URL (e);
    }

    void run (juce::String endpointBase,
              juce::String model,
              juce::String key,
              juce::String prompt,
              double seconds,
              juce::File outFile)
    {
        Result r;
        const double began = juce::Time::getMillisecondCounterHiRes();
        // This JUCE has no Time::MillisecondTimer, so the elapsed time is taken
        // from the same clock the caller uses; a small helper keeps the four
        // read sites from each re-deriving it.
        auto elapsed = [&began] { return juce::Time::getMillisecondCounterHiRes() - began; };

        try
        {
            juce::DynamicObject::Ptr bodyObj = new juce::DynamicObject();
            bodyObj->setProperty ("model", model.isEmpty() ? juce::String ("default") : model);
            bodyObj->setProperty ("prompt", prompt);
            bodyObj->setProperty ("seconds", seconds);
            // A single short clip is the whole point; ask for one and say so,
            // so a service that would otherwise return a batch of takes does
            // not. Harmless for one that ignores the field.
            bodyObj->setProperty ("n", 1);

            juce::String headers = "Content-Type: application/json\r\nAccept: application/json\r\n";
            if (key.isNotEmpty())
                headers += "Authorization: Bearer " + key + "\r\n";

            if (cancel_.load())
                throw std::runtime_error ("cancelled");

            int status = 0;
            juce::StringPairArray responseHeaders;
            juce::URL url = generationUrl (endpointBase)
                                .withPOSTData (juce::JSON::toString (juce::var (bodyObj.get()), false));

            std::unique_ptr<juce::InputStream> stream (
                url.createInputStream (juce::URL::InputStreamOptions (
                                           juce::URL::ParameterHandling::inPostData)
                                           .withExtraHeaders (headers)
                                           // Generous: a service that renders
                                           // audio is slower than a chat model,
                                           // and cutting it off at the chat
                                           // timeout would fail requests that
                                           // were about to succeed.
                                           .withConnectionTimeoutMs (120000)
                                           .withResponseHeaders (&responseHeaders)
                                           .withStatusCode (&status)));

            r.httpStatus = status;
            r.seconds = elapsed() / 1000.0;

            if (cancel_.load())
                throw std::runtime_error ("cancelled");

            if (stream == nullptr)
                throw std::runtime_error ("could not reach " + endpointBase.toStdString());

            // JSON answers are text; a service that replies with the wav bytes
            // directly is also reasonable, so the content type decides which
            // reading to attempt rather than assuming.
            const juce::String contentType = responseHeaders.getValue ("Content-Type", "");

            if (status >= 400)
            {
                const juce::String text = stream->readEntireStreamAsString();
                juce::String hint = text.length() > 300 ? text.substring (0, 300) : text;
                throw std::runtime_error ("HTTP " + std::to_string (status) + ": " + hint.toStdString());
            }

            if (contentType.containsIgnoreCase ("audio/")
                || contentType.containsIgnoreCase ("application/octet-stream"))
            {
                // Raw bytes: write straight to disk and let the format reader
                // make sense of them, which also covers a wav with a header.
                juce::MemoryBlock block;
                stream->readIntoMemoryBlock (block);
                if (block.getSize() == 0)
                    throw std::runtime_error ("the service returned an empty body");

                writeBytes (block.getData(), (int) block.getSize(), outFile, r);
            }
            else
            {
                const juce::String text = stream->readEntireStreamAsString();
                decodeJsonAnswer (text, outFile, r);
            }

            r.seconds = elapsed() / 1000.0;
            r.file = outFile;
        }
        catch (const std::exception& e)
        {
            r.ok = false;
            r.error = juce::String (e.what());
        }
        catch (...)
        {
            r.ok = false;
            r.error = "unknown failure while generating";
        }

        {
            const juce::ScopedLock sl (lock_);
            result_ = r;
            haveResult_ = true;
        }
        running_.store (false);
    }

    // The JSON shapes seen in the wild: {"audio": "<base64>"} and
    // {"data":[{"b64_json":"..."}]} are the two the OpenAI-shaped services use,
    // and a plain url field is common enough to follow. Anything else is
    // reported with the top-level keys it did have, because "unexpected
    // response" with no detail is a support ticket, not an error message.
    void decodeJsonAnswer (const juce::String& text, const juce::File& outFile, Result& r)
    {
        const juce::var parsed = juce::JSON::parse (text);
        const juce::DynamicObject* obj = parsed.getDynamicObject();
        if (obj == nullptr)
        {
            r.note = "the service did not return JSON";
            throw std::runtime_error (firstLine (text).toStdString());
        }

        juce::String b64;
        juce::String url;

        if (obj->hasProperty ("audio"))
            b64 = obj->getProperty ("audio").toString();
        else if (obj->hasProperty ("b64_json"))
            b64 = obj->getProperty ("b64_json").toString();
        else if (obj->hasProperty ("url"))
            url = obj->getProperty ("url").toString();
        else if (obj->hasProperty ("data"))
        {
            const juce::Array<juce::var>* arr = obj->getProperty ("data").getArray();
            if (arr != nullptr && ! arr->isEmpty())
            {
                const juce::DynamicObject* first = arr->getFirst().getDynamicObject();
                if (first != nullptr)
                {
                    if (first->hasProperty ("b64_json"))
                        b64 = first->getProperty ("b64_json").toString();
                    else if (first->hasProperty ("audio"))
                        b64 = first->getProperty ("audio").toString();
                    else if (first->hasProperty ("url"))
                        url = first->getProperty ("url").toString();
                }
            }
        }

        if (b64.isNotEmpty())
        {
            juce::MemoryOutputStream decoded;
            if (! juce::Base64::convertFromBase64 (decoded, b64))
                throw std::runtime_error ("the audio field was not valid base64");
            writeBytes (decoded.getData(), (int) decoded.getDataSize(), outFile, r);
            return;
        }

        if (url.isNotEmpty())
        {
            fetchUrl (url, outFile, r);
            return;
        }

        juce::StringArray keys;
        for (const auto& prop : obj->getProperties())
            keys.add (prop.name.toString());
        r.note = "response keys: " + keys.joinIntoString (", ");
        throw std::runtime_error ("no audio in the response (looked for audio, b64_json, url, data[])");
    }

    void fetchUrl (const juce::String& url, const juce::File& outFile, Result& r)
    {
        int status = 0;
        std::unique_ptr<juce::InputStream> stream (
            juce::URL (url).createInputStream (juce::URL::InputStreamOptions (
                                                   juce::URL::ParameterHandling::inAddress)
                                                   .withConnectionTimeoutMs (120000)
                                                   .withStatusCode (&status)));
        if (stream == nullptr)
            throw std::runtime_error ("could not download the generated audio");
        if (status >= 400)
            throw std::runtime_error ("HTTP " + std::to_string (status) + " downloading the audio");

        juce::MemoryBlock block;
        stream->readIntoMemoryBlock (block);
        if (block.getSize() == 0)
            throw std::runtime_error ("the downloaded audio was empty");
        writeBytes (block.getData(), (int) block.getSize(), outFile, r);
    }

    // The bytes are whatever the service sent: a wav, an mp3, a flac. Rather
    // than guess, they are handed to the format manager, which reads the
    // header and reports what it is - and it also tells us the length, which
    // is the one number worth telling the user ("3.2 s of audio").
    void writeBytes (const void* data, int size, const juce::File& outFile, Result& r)
    {
        outFile.getParentDirectory().createDirectory();

        // Write first: a reader wants a file on disk, and bytes that do not
        // parse are still worth keeping so the user can go and look at what
        // actually came back.
        juce::MemoryInputStream in (data, (size_t) size, false);
        if (! outFile.replaceWithData (data, (size_t) size))
            throw std::runtime_error ("could not write " + outFile.getFileName().toStdString());

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (outFile));
        if (reader == nullptr)
            throw std::runtime_error ("the service's answer is not audio this build can read "
                                      "(kept at " + outFile.getFileName().toStdString() + ")");

        r.ok = true;
        r.file = outFile;
        r.note = juce::String (reader->lengthInSamples / juce::jmax (1.0, reader->sampleRate), 2)
                 + " s, " + juce::String ((int) reader->numChannels) + " ch, "
                 + juce::String (reader->sampleRate / 1000.0, 1) + " kHz";
    }

    static juce::String firstLine (const juce::String& text)
    {
        juce::String t = text.trim();
        const int nl = t.indexOfChar ('\n');
        if (nl > 0)
            t = t.substring (0, nl);
        return t.length() > 200 ? t.substring (0, 200) : t;
    }

    std::thread worker_;
    std::atomic<bool> running_ { false };
    std::atomic<bool> cancel_ { false };

    mutable juce::CriticalSection lock_;
    Result result_;
    bool haveResult_ = false;
};
