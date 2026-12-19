// plugin_audio_in_test: verifies VST3 sidechain bus ABI (Vst::kAux) & process/bypass, CLAP non-main audio input port & process,
// bus layout support, no dry input-to-output leak (active & bypassed), and end-to-end audio input through Processor::processBlock.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>

#include <pluginterfaces/base/ipluginbase.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivstcomponent.h>
#include <pluginterfaces/vst/ivstparameterchanges.h>

#if JUCE_MAC
#include <CoreFoundation/CoreFoundation.h>
#endif

#ifdef HAS_CLAP_JUCE_EXTENSIONS
#include <clap/clap.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "PluginProcessor.h"

namespace {

constexpr bool kIsEffect = !JucePlugin_IsSynth;

int fails = 0;
void check(bool ok, const std::string& what)
{
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++fails;
}

void set_env(const char* k, const char* v)
{
#if JUCE_WINDOWS
    _putenv_s(k, v ? v : "");
#else
    if (v && *v) setenv(k, v, 1);
    else unsetenv(k);
#endif
}

std::string utf16_to_ascii(const Steinberg::Vst::String128 s)
{
    std::string out;
    for (int i = 0; i < 128 && s[i]; ++i) out.push_back(char(s[i] & 0x7F));
    return out;
}

// Minimal VST3 IParameterChanges delivering a single parameter change (used to test VST3 kIsBypass)
class SingleParamQueue final : public Steinberg::Vst::IParamValueQueue {
public:
    SingleParamQueue(Steinberg::Vst::ParamID id, Steinberg::Vst::ParamValue val) : id_(id), val_(val) {}
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID, void** obj) override { *obj = nullptr; return Steinberg::kNoInterface; }
    Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
    Steinberg::uint32 PLUGIN_API release() override { return 1; }
    Steinberg::Vst::ParamID PLUGIN_API getParameterId() override { return id_; }
    Steinberg::int32 PLUGIN_API getPointCount() override { return 1; }
    Steinberg::tresult PLUGIN_API getPoint(Steinberg::int32 idx, Steinberg::int32& offset, Steinberg::Vst::ParamValue& value) override
    {
        if (idx != 0) return Steinberg::kResultFalse;
        offset = 0; value = val_;
        return Steinberg::kResultOk;
    }
    Steinberg::tresult PLUGIN_API addPoint(Steinberg::int32, Steinberg::Vst::ParamValue, Steinberg::int32&) override { return Steinberg::kResultFalse; }
private:
    Steinberg::Vst::ParamID id_;
    Steinberg::Vst::ParamValue val_;
};

class SingleParamChanges final : public Steinberg::Vst::IParameterChanges {
public:
    SingleParamChanges(Steinberg::Vst::ParamID id, Steinberg::Vst::ParamValue val) : q_(id, val) {}
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID, void** obj) override { *obj = nullptr; return Steinberg::kNoInterface; }
    Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
    Steinberg::uint32 PLUGIN_API release() override { return 1; }
    Steinberg::int32 PLUGIN_API getParameterCount() override { return 1; }
    Steinberg::Vst::IParamValueQueue* PLUGIN_API getParameterData(Steinberg::int32 idx) override { return idx == 0 ? &q_ : nullptr; }
    Steinberg::Vst::IParamValueQueue* PLUGIN_API addParameterData(const Steinberg::Vst::ParamID&, Steinberg::int32&) override { return nullptr; }
private:
    SingleParamQueue q_;
};

void test_vst3_binary(const juce::String& vst3Path)
{
    std::printf("[VST3 ABI] %s\n", vst3Path.toRawUTF8());
    juce::DynamicLibrary lib;
    check(lib.open(vst3Path), "open VST3 binary");
    if (!lib.getNativeHandle()) return;

#if JUCE_WINDOWS
    using InitFn = bool (*)();
    using ExitFn = bool (*)();
    auto* initDll = reinterpret_cast<InitFn>(lib.getFunction("InitDll"));
    auto* exitDll = reinterpret_cast<ExitFn>(lib.getFunction("ExitDll"));
    if (initDll) check(initDll(), "InitDll()");
#elif JUCE_LINUX || JUCE_BSD
    using EntryFn = bool (*)(void*);
    using ExitFn = bool (*)();
    auto* modEntry = reinterpret_cast<EntryFn>(lib.getFunction("ModuleEntry"));
    auto* modExit = reinterpret_cast<ExitFn>(lib.getFunction("ModuleExit"));
    if (modEntry) check(modEntry(lib.getNativeHandle()), "ModuleEntry()");
#elif JUCE_MAC
    using EntryFn = bool (*)(CFBundleRef);
    using ExitFn = bool (*)();
    auto* bundleEntry = reinterpret_cast<EntryFn>(lib.getFunction("bundleEntry"));
    auto* bundleExit = reinterpret_cast<ExitFn>(lib.getFunction("bundleExit"));
    CFBundleRef bundleRef = nullptr;
    {
        juce::File f(vst3Path);
        while (f.getParentDirectory() != f && !f.hasFileExtension(".vst3")) f = f.getParentDirectory();
        const std::string p = f.getFullPathName().toStdString();
        if (CFURLRef url = CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(p.data()), CFIndex(p.size()), true)) {
            bundleRef = CFBundleCreate(kCFAllocatorDefault, url);
            CFRelease(url);
        }
    }
    if (bundleEntry) check(bundleEntry(bundleRef), "bundleEntry(CFBundleRef)");
#endif

    using FactoryFn = Steinberg::IPluginFactory* (PLUGIN_API*)();
    auto* getFactory = reinterpret_cast<FactoryFn>(lib.getFunction("GetPluginFactory"));
    check(getFactory != nullptr, "GetPluginFactory exported");
    if (getFactory) {
        Steinberg::IPluginFactory* factory = getFactory();
        check(factory != nullptr, "GetPluginFactory() non-null");
        if (factory) {
            Steinberg::PClassInfo audioClass{};
            bool foundAudio = false;
            const Steinberg::int32 count = factory->countClasses();
            for (Steinberg::int32 i = 0; i < count; ++i) {
                Steinberg::PClassInfo ci{};
                if (factory->getClassInfo(i, &ci) == Steinberg::kResultOk &&
                    std::strcmp(ci.category, kVstAudioEffectClass) == 0) {
                    audioClass = ci;
                    foundAudio = true;
                    break;
                }
            }
            check(foundAudio, "found kVstAudioEffectClass in factory");
            if (foundAudio) {
                Steinberg::Vst::IComponent* comp = nullptr;
                const auto cr = factory->createInstance(audioClass.cid, Steinberg::Vst::IComponent_iid, reinterpret_cast<void**>(&comp));
                check(cr == Steinberg::kResultOk && comp != nullptr, "create IComponent");
                if (comp) {
                    check(comp->initialize(nullptr) == Steinberg::kResultOk, "IComponent::initialize");

                    const auto inBuses = comp->getBusCount(Steinberg::Vst::kAudio, Steinberg::Vst::kInput);
                    const auto outBuses = comp->getBusCount(Steinberg::Vst::kAudio, Steinberg::Vst::kOutput);
                    check(inBuses == 1, "VST3 has 1 audio input bus");
                    check(outBuses == 6, "VST3 has 6 audio output buses (main + 5 aux)");

                    Steinberg::Vst::BusInfo inInfo{};
                    check(comp->getBusInfo(Steinberg::Vst::kAudio, Steinberg::Vst::kInput, 0, inInfo) == Steinberg::kResultOk,
                          "getBusInfo(kAudio, kInput, 0)");
                    check(inInfo.busType == (kIsEffect ? Steinberg::Vst::kMain : Steinberg::Vst::kAux),
                          kIsEffect ? "VST3 input bus 0 busType == Vst::kMain (A-Series FX)"
                                    : "VST3 input bus 0 busType == Vst::kAux (required for Cubase sidechain)");
                    check(((inInfo.flags & Steinberg::Vst::BusInfo::kDefaultActive) != 0) == kIsEffect,
                          kIsEffect ? "VST3 input bus 0 is kDefaultActive (A-Series FX)"
                                    : "VST3 input bus 0 is not kDefaultActive");
                    check(inInfo.channelCount == 2, "VST3 input bus 0 is stereo (2 ch)");
                    check(utf16_to_ascii(inInfo.name) == "Audio In", "VST3 input bus 0 name == \"Audio In\"");

                    Steinberg::Vst::BusInfo outInfo{};
                    check(comp->getBusInfo(Steinberg::Vst::kAudio, Steinberg::Vst::kOutput, 0, outInfo) == Steinberg::kResultOk,
                          "getBusInfo(kAudio, kOutput, 0)");
                    check(outInfo.busType == Steinberg::Vst::kMain, "VST3 output bus 0 busType == Vst::kMain");
                    check((outInfo.flags & Steinberg::Vst::BusInfo::kDefaultActive) != 0,
                          "VST3 output bus 0 is kDefaultActive");

                    // Activate/deactivate sidechain input bus, set stereo/mono arrangements, and run active + bypassed process()
                    Steinberg::Vst::IAudioProcessor* proc = nullptr;
                    check(comp->queryInterface(Steinberg::Vst::IAudioProcessor_iid, reinterpret_cast<void**>(&proc)) == Steinberg::kResultOk && proc != nullptr,
                          "queryInterface(IAudioProcessor)");
                    if (proc) {
                        Steinberg::Vst::SpeakerArrangement inStereo = Steinberg::Vst::SpeakerArr::kStereo;
                        Steinberg::Vst::SpeakerArrangement inMono = Steinberg::Vst::SpeakerArr::kMono;
                        Steinberg::Vst::SpeakerArrangement outs[6] = {
                            Steinberg::Vst::SpeakerArr::kStereo, Steinberg::Vst::SpeakerArr::kStereo,
                            Steinberg::Vst::SpeakerArr::kStereo, Steinberg::Vst::SpeakerArr::kStereo,
                            Steinberg::Vst::SpeakerArr::kStereo, Steinberg::Vst::SpeakerArr::kStereo,
                        };
                        check(comp->activateBus(Steinberg::Vst::kAudio, Steinberg::Vst::kInput, 0, true) == Steinberg::kResultOk,
                              "activateBus(input 0, true)");
                        check(proc->setBusArrangements(&inMono, 1, outs, 6) == Steinberg::kResultOk,
                              "setBusArrangements(mono sidechain + 6 stereo outs)");
                        check(proc->setBusArrangements(&inStereo, 1, outs, 6) == Steinberg::kResultOk,
                              "setBusArrangements(stereo sidechain + 6 stereo outs)");
                        check(comp->activateBus(Steinberg::Vst::kAudio, Steinberg::Vst::kOutput, 0, true) == Steinberg::kResultOk,
                              "activateBus(output 0, true)");

                        constexpr int kBlock = 256;
                        Steinberg::Vst::ProcessSetup setup{};
                        setup.processMode = Steinberg::Vst::kRealtime;
                        setup.symbolicSampleSize = Steinberg::Vst::kSample32;
                        setup.maxSamplesPerBlock = kBlock;
                        setup.sampleRate = 48000.0;
                        check(proc->setupProcessing(setup) == Steinberg::kResultOk, "IAudioProcessor::setupProcessing");
                        check(comp->setActive(true) == Steinberg::kResultOk, "IComponent::setActive(true)");
                        check(proc->setProcessing(true) == Steinberg::kResultOk, "IAudioProcessor::setProcessing(true)");

                        std::vector<float> inL(kBlock), inR(kBlock), outL(kBlock, 0.25f), outR(kBlock, 0.25f);
                        for (int i = 0; i < kBlock; ++i) {
                            inL[size_t(i)] = 0.5f * float(std::sin(6.283185307179586 * 1000.0 * double(i) / 48000.0));
                            inR[size_t(i)] = -inL[size_t(i)];
                        }
                        float* inPtrs[2] = {inL.data(), inR.data()};
                        float* outPtrs[2] = {outL.data(), outR.data()};
                        Steinberg::Vst::AudioBusBuffers inBus{};
                        inBus.numChannels = 2; inBus.channelBuffers32 = inPtrs;
                        Steinberg::Vst::AudioBusBuffers outBus{};
                        outBus.numChannels = 2; outBus.channelBuffers32 = outPtrs;

                        Steinberg::Vst::ProcessData data{};
                        data.processMode = Steinberg::Vst::kRealtime;
                        data.symbolicSampleSize = Steinberg::Vst::kSample32;
                        data.numSamples = kBlock;
                        data.numInputs = 1; data.inputs = &inBus;
                        data.numOutputs = 1; data.outputs = &outBus;
                        check(proc->process(data) == Steinberg::kResultOk, "VST3 process() with stereo kAux input");
                        float pkActive = 0.0f;
                        for (int i = 0; i < kBlock; ++i) pkActive = std::max(pkActive, std::max(std::fabs(outL[size_t(i)]), std::fabs(outR[size_t(i)])));
                        check(pkActive < 1e-6f, "VST3 active process() does not leak dry sidechain to output");

                        // Now engage VST3 bypass parameter ('byps' = 0x62797073) with active audio input
                        std::fill(outL.begin(), outL.end(), 0.25f);
                        std::fill(outR.begin(), outR.end(), 0.25f);
                        SingleParamChanges bypassOn(0x62797073, 1.0);
                        data.inputParameterChanges = &bypassOn;
                        check(proc->process(data) == Steinberg::kResultOk, "VST3 bypassed process() with stereo input");
                        if (!kIsEffect) {
                            float pkBypass = 0.0f;
                            for (int i = 0; i < kBlock; ++i) pkBypass = std::max(pkBypass, std::max(std::fabs(outL[size_t(i)]), std::fabs(outR[size_t(i)])));
                            check(pkBypass < 1e-6f, "VST3 bypassed process() does not leak dry sidechain to output");
                        } else {
                            float maxDiff = 0.0f;
                            for (int i = 0; i < kBlock; ++i)
                                maxDiff = std::max(maxDiff, std::max(std::fabs(outL[size_t(i)] - inL[size_t(i)]),
                                                                     std::fabs(outR[size_t(i)] - inR[size_t(i)])));
                            check(maxDiff < 1e-5f, "VST3 FX bypassed process() passes main stereo input dry");
                        }

                        proc->setProcessing(false);
                        comp->setActive(false);
                        check(comp->activateBus(Steinberg::Vst::kAudio, Steinberg::Vst::kInput, 0, false) == Steinberg::kResultOk,
                              "activateBus(input 0, false)");
                        proc->release();
                    }

                    comp->terminate();
                    comp->release();
                }
            }
            factory->release();
        }
    }

#if JUCE_WINDOWS
    if (exitDll) exitDll();
#elif JUCE_LINUX || JUCE_BSD
    if (modExit) modExit();
#elif JUCE_MAC
    if (bundleExit) bundleExit();
    if (bundleRef) CFRelease(bundleRef);
#endif
    lib.close();
}

#ifdef HAS_CLAP_JUCE_EXTENSIONS
void test_clap_binary(const juce::String& clapPath)
{
    std::printf("[CLAP ABI] %s\n", clapPath.toRawUTF8());
    juce::DynamicLibrary lib;
    check(lib.open(clapPath), "open CLAP binary");
    if (!lib.getNativeHandle()) return;

    auto* entry = reinterpret_cast<const clap_plugin_entry_t*>(lib.getFunction("clap_entry"));
    check(entry != nullptr && clap_version_is_compatible(entry->clap_version), "clap_entry compatible");
    if (entry && entry->init(clapPath.toRawUTF8())) {
        auto* factory = static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
        check(factory != nullptr && factory->get_plugin_count(factory) == 1, "CLAP factory with 1 plugin");
        if (factory) {
            const clap_plugin_descriptor_t* desc = factory->get_plugin_descriptor(factory, 0);
            static const clap_host_t host = {
                CLAP_VERSION_INIT, nullptr, "plugin_audio_in_test", "A-Series", "", "1.0",
                [](const clap_host_t*, const char*) -> const void* { return nullptr; },
                [](const clap_host_t*) {}, [](const clap_host_t*) {}, [](const clap_host_t*) {}
            };
            const clap_plugin_t* p = desc ? factory->create_plugin(factory, &host, desc->id) : nullptr;
            check(p != nullptr && p->init(p), "create and init CLAP instance");
            if (p) {
                auto* ap = static_cast<const clap_plugin_audio_ports_t*>(p->get_extension(p, CLAP_EXT_AUDIO_PORTS));
                check(ap != nullptr, "CLAP_EXT_AUDIO_PORTS present");
                if (ap) {
                    check(ap->count(p, true) == 1, "CLAP has 1 audio input port");
                    check(ap->count(p, false) == 6, "CLAP has 6 audio output ports");
                    clap_audio_port_info_t info{};
                    check(ap->get(p, 0, true, &info), "CLAP audio_ports.get(0, input)");
                    check(info.channel_count == 2, "CLAP audio input port is stereo");
                    check(((info.flags & CLAP_AUDIO_PORT_IS_MAIN) != 0) == kIsEffect,
                          kIsEffect ? "CLAP audio input port IS marked CLAP_AUDIO_PORT_IS_MAIN (A-Series FX)"
                                    : "CLAP audio input port is NOT marked CLAP_AUDIO_PORT_IS_MAIN");
                    check(std::string(info.name) == "Audio In", "CLAP audio input port name == \"Audio In\"");
                }

                // Run a CLAP process() block with non-zero stereo audio input and sentinel output buffers
                constexpr uint32_t kBlock = 256;
                check(p->activate(p, 48000.0, 1, kBlock), "CLAP activate at 48 kHz");
                check(p->start_processing(p), "CLAP start_processing");
                std::vector<float> inL(kBlock), inR(kBlock);
                for (uint32_t i = 0; i < kBlock; ++i) {
                    inL[i] = 0.5f * float(std::sin(6.283185307179586 * 1000.0 * double(i) / 48000.0));
                    inR[i] = -inL[i];
                }
                float* inPtrs[2] = {inL.data(), inR.data()};
                clap_audio_buffer_t inBuf{};
                inBuf.data32 = inPtrs; inBuf.channel_count = 2;

                std::vector<std::vector<float>> outBufs(12, std::vector<float>(kBlock, 0.25f));
                std::vector<float*> outPtrs(12);
                for (size_t c = 0; c < 12; ++c) outPtrs[c] = outBufs[c].data();
                clap_audio_buffer_t outPorts[6]{};
                for (int b = 0; b < 6; ++b) { outPorts[b].data32 = outPtrs.data() + 2 * b; outPorts[b].channel_count = 2; }

                clap_input_events_t inEv{nullptr, [](const clap_input_events_t*) -> uint32_t { return 0; },
                                         [](const clap_input_events_t*, uint32_t) -> const clap_event_header_t* { return nullptr; }};
                clap_output_events_t outEv{nullptr, [](const clap_output_events_t*, const clap_event_header_t*) -> bool { return true; }};
                clap_process_t proc{};
                proc.frames_count = kBlock;
                proc.audio_inputs = &inBuf; proc.audio_inputs_count = 1;
                proc.audio_outputs = outPorts; proc.audio_outputs_count = 6;
                proc.in_events = &inEv; proc.out_events = &outEv;
                check(p->process(p, &proc) != CLAP_PROCESS_ERROR, "CLAP process() with stereo aux input");
                float pkClap = 0.0f;
                for (const auto& ch : outBufs)
                    for (float s : ch) pkClap = std::max(pkClap, std::fabs(s));
                check(pkClap < 1e-6f, "CLAP process() does not leak dry aux input to any output port");

                p->stop_processing(p);
                p->deactivate(p);
                p->destroy(p);
            }
        }
        entry->deinit();
    }
    lib.close();
}
#endif

void test_processor_audio_input()
{
    std::printf("[Processor] bus layouts, bypass & audio input\n");
    aseries::Processor proc;

    // 1. Extension metadata
    auto* vst3Ext = proc.getVST3ClientExtensions();
    check(vst3Ext != nullptr && vst3Ext->getPluginHasMainInput() == kIsEffect,
          kIsEffect ? "Processor::getVST3ClientExtensions()->getPluginHasMainInput() == true (A-Series FX)"
                    : "Processor::getVST3ClientExtensions()->getPluginHasMainInput() == false");
#ifdef HAS_CLAP_JUCE_EXTENSIONS
    check(proc.isInputMain(0) == kIsEffect,
          kIsEffect ? "Processor::isInputMain(0) == true (A-Series FX)" : "Processor::isInputMain(0) == false");
#endif

    // 2. isBusesLayoutSupported matrix
    auto layoutWithIn = [&](const juce::AudioChannelSet& inSet) {
        auto l = proc.getBusesLayout();
        l.inputBuses.set(0, inSet);
        return l;
    };
    check(proc.isBusesLayoutSupported(layoutWithIn(juce::AudioChannelSet::disabled())), "supports disabled input");
    check(proc.isBusesLayoutSupported(layoutWithIn(juce::AudioChannelSet::mono())), "supports mono input");
    check(proc.isBusesLayoutSupported(layoutWithIn(juce::AudioChannelSet::stereo())), "supports stereo input");
    check(!proc.isBusesLayoutSupported(layoutWithIn(juce::AudioChannelSet::quadraphonic())), "rejects 4ch input");
    check(!proc.isBusesLayoutSupported(layoutWithIn(juce::AudioChannelSet::discreteChannels(2))), "rejects discrete 2ch input");
    {
        auto badOut = proc.getBusesLayout();
        badOut.outputBuses.set(0, juce::AudioChannelSet::mono());
        check(!proc.isBusesLayoutSupported(badOut), "rejects mono main output");
    }

    // 3. Enable stereo input bus and prepare at 48 kHz (exercises resampling path)
    constexpr double kRate = 48000.0;
    constexpr int kBlock = 480;
    constexpr double kTwoPi = 6.28318530717958647692;
    check(proc.getBus(true, 0)->setCurrentLayout(juce::AudioChannelSet::stereo()), "enable stereo Audio In");
    proc.prepareToPlay(kRate, kBlock);

    juce::AudioBuffer<float> buf(2, kBlock);
    juce::MidiBuffer midi;
    long samplePos = 0;

    auto run_blocks = [&](int count, float sineAmp, int channelsToFill, double& maxOutPeak) {
        maxOutPeak = 0.0;
        for (int b = 0; b < count; ++b) {
            buf.clear();
            if (sineAmp > 0.0f) {
                for (int i = 0; i < kBlock; ++i, ++samplePos) {
                    const float v = sineAmp * float(std::sin(kTwoPi * 1000.0 * double(samplePos) / kRate));
                    for (int c = 0; c < channelsToFill; ++c) buf.setSample(c, i, v);
                }
            } else {
                samplePos += kBlock;
            }
            midi.clear();
            proc.processBlock(buf, midi);
            for (int c = 0; c < buf.getNumChannels(); ++c)
                maxOutPeak = std::max(maxOutPeak, double(buf.getMagnitude(c, 0, kBlock)));
        }
    };

    // Unconditional checks (always execute even when firmware is absent, e.g. CI):
    // - 0-sample block
    {
        juce::AudioBuffer<float> emptyBuf(2, 0);
        juce::MidiBuffer m;
        m.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
        proc.processBlock(emptyBuf, m);
        check(m.isEmpty(), "0-sample processBlock clears MIDI and handles empty buffer");
    }
    // - processBlock with non-zero stereo sine input (no dry leak)
    {
        double pk = 0.0;
        run_blocks(2, 0.5f, 2, pk);
        check(pk < 1e-5, "processBlock does not leak dry stereo input to output (unconditional)");
    }
    // - processBlockBypassed with non-zero audio input + MIDI
    {
        for (int i = 0; i < kBlock; ++i) {
            const float v = 0.5f * float(std::sin(kTwoPi * 1000.0 * double(i) / kRate));
            buf.setSample(0, i, v);
            buf.setSample(1, i, -v);
        }
        midi.clear();
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
        proc.processBlockBypassed(buf, midi);
        if (!kIsEffect) {
            const double pk = std::max(double(buf.getMagnitude(0, 0, kBlock)), double(buf.getMagnitude(1, 0, kBlock)));
            check(pk < 1e-6 && midi.isEmpty(), "processBlockBypassed clears stereo sidechain audio and MIDI");
        } else {
            double maxDiff = 0.0;
            for (int i = 0; i < kBlock; ++i) {
                const float v = 0.5f * float(std::sin(kTwoPi * 1000.0 * double(i) / kRate));
                maxDiff = std::max(maxDiff, std::max(double(std::fabs(buf.getSample(0, i) - v)),
                                                     double(std::fabs(buf.getSample(1, i) + v))));
            }
            check(maxDiff < 1e-6 && midi.isEmpty(), "processBlockBypassed passes stereo main audio dry and clears MIDI (A-Series FX)");

            // Also verify mono-in -> stereo-out dry pass-through and aux output clearing on FX bypass
            check(proc.getBus(true, 0)->setCurrentLayout(juce::AudioChannelSet::mono()), "FX bypass: switch to mono input");
            check(proc.getBus(false, 1)->setCurrentLayout(juce::AudioChannelSet::stereo()), "FX bypass: enable aux bus 1");
            juce::AudioBuffer<float> multiBuf(4, kBlock);
            for (int i = 0; i < kBlock; ++i) {
                const float v = 0.5f * float(std::sin(kTwoPi * 1000.0 * double(i) / kRate));
                multiBuf.setSample(0, i, v);
                multiBuf.setSample(1, i, 0.25f);
                multiBuf.setSample(2, i, 0.25f);
                multiBuf.setSample(3, i, 0.25f);
            }
            midi.clear();
            proc.processBlockBypassed(multiBuf, midi);
            double monoDiff = 0.0;
            for (int i = 0; i < kBlock; ++i) {
                const float v = 0.5f * float(std::sin(kTwoPi * 1000.0 * double(i) / kRate));
                monoDiff = std::max(monoDiff, std::max(double(std::fabs(multiBuf.getSample(0, i) - v)),
                                                       double(std::fabs(multiBuf.getSample(1, i) - v))));
            }
            const double auxPk = std::max(double(multiBuf.getMagnitude(2, 0, kBlock)), double(multiBuf.getMagnitude(3, 0, kBlock)));
            check(monoDiff < 1e-6 && auxPk < 1e-6, "processBlockBypassed duplicates mono main input to L/R and clears aux bus (A-Series FX)");
            check(proc.getBus(false, 1)->setCurrentLayout(juce::AudioChannelSet::disabled()), "FX bypass: disable aux bus 1");
            check(proc.getBus(true, 0)->setCurrentLayout(juce::AudioChannelSet::stereo()), "FX bypass: restore stereo input");
        }
    }

    // Wait for boot (up to 15 s wall time) while feeding a 0.5-amplitude sine: dry input MUST NOT leak to outputs
    double bootLeakPeak = 0.0;
    const auto t0 = std::chrono::steady_clock::now();
    while (proc.status() == aseries::Processor::Status::Booting &&
           std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < 15.0) {
        double pk = 0.0;
        run_blocks(1, 0.5f, 2, pk);
        bootLeakPeak = std::max(bootLeakPeak, pk);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(bootLeakPeak < 1e-5, "no dry input leaks to output while booting/locked (peak " + std::to_string(bootLeakPeak) + ")");

    if (proc.status() != aseries::Processor::Status::Running) {
        std::printf("  note firmware not available (%s) — skipping live REC meter check\n",
                    proc.status_text().toRawUTF8());
        proc.releaseResources();
        return;
    }

    // 4. End-to-end with booted firmware (isolated temp settings & factory EEPROM): press REC (11) then F2 (1) -> RECORD meter
    proc.rec_vol = 0.5;   // unity (12 o'clock)
    auto press = [&](int key) {
        double pk = 0.0;
        proc.push({aseries::PanelEvent::Key, key, 1});
        run_blocks(25, 0.0f, 2, pk);   // 250 ms held
        proc.push({aseries::PanelEvent::Key, key, 0});
        run_blocks(120, 0.0f, 2, pk);  // 1.2 s settle
    };
    press(11);   // REC
    press(1);    // F2 (RECORD page with L/R level meter)

    auto capture_lcd = [&] {
        aseries::PanelOut po;
        proc.pull(po, 0);
        return po.lcd;
    };
    auto diff_pixels = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
        int diff = 0;
        const size_t n = std::min(a.size(), b.size());
        for (size_t i = 0; i < n; ++i) diff += (a[i] != b[i]) ? 1 : 0;
        return diff;
    };

    double idleOutPeak = 0.0;
    run_blocks(60, 0.0f, 2, idleOutPeak);   // 0.6 s silence
    const auto lcdSilent = capture_lcd();

    double sineOutPeak = 0.0;
    run_blocks(60, 0.7f, 2, sineOutPeak);   // 0.6 s stereo 1 kHz sine at 48 kHz
    const auto lcdStereo = capture_lcd();
    const int stereoDiff = diff_pixels(lcdSilent, lcdStereo);
    std::printf("  REC LCD diff vs silent: stereo_sine=%d px (outPeak=%.6f)\n", stereoDiff, sineOutPeak);
    check(stereoDiff >= 100,
          "stereo audio input reaches A/D converter and drives REC level meter (was 0 before buffer.clear() fix)");
    check(sineOutPeak < 1e-4, "no dry input leaks into output buffer while running");

    // REC VOL = 0 -> A/D converter receives silence even with Audio In bus enabled
    proc.rec_vol = 0.0;
    double mutedOutPeak = 0.0;
    run_blocks(80, 0.7f, 2, mutedOutPeak);
    const int mutedDiff = diff_pixels(lcdSilent, capture_lcd());
    std::printf("  REC LCD diff with REC VOL=0: %d px\n", mutedDiff);
    check(mutedDiff == 0, "REC VOL=0 silences the A/D input");
    proc.rec_vol = 0.5;

    // Toggle Audio In off -> meter drops back; also exercises AdcIn::reset()
    run_blocks(60, 0.7f, 2, sineOutPeak);
    check(proc.getBus(true, 0)->setCurrentLayout(juce::AudioChannelSet::disabled()), "disable Audio In");
    double offOutPeak = 0.0;
    run_blocks(80, 0.7f, 2, offOutPeak);
    const int offDiff = diff_pixels(lcdSilent, capture_lcd());
    std::printf("  REC LCD diff after disabling Audio In: %d px\n", offDiff);
    check(offDiff == 0, "REC level meter returns to silent baseline when Audio In bus is disabled");

    // Re-enable Audio In in mono -> meter rises again (verifies AdcIn::reset() + mono duplication)
    check(proc.getBus(true, 0)->setCurrentLayout(juce::AudioChannelSet::mono()), "re-enable Audio In as mono");
    double monoOutPeak = 0.0;
    run_blocks(60, 0.7f, 1, monoOutPeak);
    const int monoDiff = diff_pixels(lcdSilent, capture_lcd());
    std::printf("  REC LCD diff with mono Audio In: %d px (outPeak=%.6f)\n", monoDiff, monoOutPeak);
    check(monoDiff >= 100, "mono audio input drives REC level meter after re-enabling bus");
    check(monoOutPeak < 1e-4, "no dry mono input leaks into output buffer");

    proc.releaseResources();
}

}  // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;

    // Read user's fw_folder read-only (if configured), then isolate all test instances in a clean temp directory
    // so live user settings, EEPROM, and INTERNAL disk are never touched or mutated.
    juce::String fwFolder;
    {
        const juce::File userSettings = aseries::Processor::settings_dir().getChildFile("A-Series.settings");
        if (userSettings.existsAsFile()) {
            juce::PropertiesFile::Options o;
            o.applicationName = "A-Series"; o.filenameSuffix = "settings"; o.folderName = "A-Series";
            o.osxLibrarySubFolder = "Application Support";
            juce::PropertiesFile pf(userSettings, o);
            fwFolder = pf.getValue("fw_folder");
        }
    }

    const juce::File tempDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("aseries_audio_in_test_" + juce::String(std::chrono::steady_clock::now().time_since_epoch().count()));
    tempDir.createDirectory();
    set_env("ASERIES_SETTINGS_DIR", tempDir.getFullPathName().toRawUTF8());

    // Keep fw_folder unset during ABI/wrapper binary tests (fast, no firmware boot needed)
    if (argc > 1 && std::strlen(argv[1]) > 0) test_vst3_binary(argv[1]);
#ifdef HAS_CLAP_JUCE_EXTENSIONS
    if (argc > 2 && std::strlen(argv[2]) > 0) test_clap_binary(argv[2]);
#endif

    // Write deterministic factory settings with fw_folder (if available) for end-to-end Processor test
    if (fwFolder.isNotEmpty()) {
        juce::PropertiesFile::Options o;
        o.applicationName = "A-Series"; o.filenameSuffix = "settings"; o.folderName = "A-Series";
        o.osxLibrarySubFolder = "Application Support";
        juce::PropertiesFile pf(tempDir.getChildFile("A-Series.settings"), o);
        pf.setValue("fw_folder", fwFolder);
        pf.setValue("a5000", true);
        pf.setValue("simm", 128);
        pf.setValue("scsi_mb", 64);
        pf.setValue("turbo_boot", true);
        pf.setValue("fast_load", true);
        pf.saveIfNeeded();
    }
    test_processor_audio_input();

    tempDir.deleteRecursively();
    std::printf("%s\n", fails ? "FAILED" : "plugin_audio_in: ok");
    return fails ? 1 : 0;
}
