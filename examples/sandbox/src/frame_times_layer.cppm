export module sandbox.frame_times_layer;

import std;
import vulkyrie;

// Without the profiler, there is nothing to show.
#if VE_PROFILING

export namespace Sandbox {
    using namespace Vulkyrie;

    /** @brief Shows where the time of a frame goes. F3 starts measuring. Pressing it again prints the times and stops
     * measuring. F4 does the same for a timeline, which is saved as `profile.json` in the working directory. */
    class FrameTimesLayer final : public Layer {
    public:
        void OnEvent(Event &event) override {
            EventDispatcher(event).Dispatch<KeyPressedEvent>([this](const KeyPressedEvent &e) {
                if (e.IsRepeat || (KeyCode::F3 != e.KeyCode && KeyCode::F4 != e.KeyCode)) {
                    return false;
                }

                if (KeyCode::F3 == e.KeyCode) {
                    toggleTimes();
                } else {
                    toggleTimeline();
                }

                return true;
            });
        }

    private:
        /** @brief Whether F3 is measuring. */
        bool mShowsTimes{ false };

        /** @brief Whether F4 is recording. */
        bool mRecordsTimeline{ false };

        // Both print with `std::println`, because a Release build leaves out `VINFO`.

        void toggleTimes() {
            mShowsTimes = !mShowsTimes;

            if (mShowsTimes) {
                std::println("Measuring. Press F3 again to see the times of the last {} frames.", TimeHistory::kCapacity);
                Profiler::SetEnabled(true);
                return;
            }

            print();
            stopIfUnused();
        }

        void toggleTimeline() {
            mRecordsTimeline = !mRecordsTimeline;

            if (mRecordsTimeline) {
                std::println("Recording a timeline. Press F4 again to save it.");

                // Don't turn the profiler on a second time, because that would delete the times that F3 is measuring.
                if (!Profiler::Enabled()) {
                    Profiler::SetEnabled(true);
                }

                Profiler::BeginTrace();
                return;
            }

            const std::filesystem::path file = std::filesystem::absolute("profile.json");

            if (Profiler::EndTrace(file)) {
                std::println("Saved the timeline in {}. Open it in ui.perfetto.dev.", file.string());
            }

            stopIfUnused();
        }

        void stopIfUnused() {
            if (!mShowsTimes && !mRecordsTimeline) {
                Profiler::SetEnabled(false);
            }
        }

        static void print() {
            std::println("{:<32}{:>30}   {:>30}", "Milliseconds", "CPU average / 99% / worst", "GPU average / 99% / worst");

            for (const ProfileRow &row : Profiler::Rows()) {
                printRow(row.Name, row.Cpu, row.Gpu);
            }

            const FrameTimes &frame = Profiler::Frame();

            printRow("Frame, without waiting", frame.Cpu, frame.Gpu);
            std::println("{:<32}{:>30}", "Frame", toText(frame.Total));
        }

        static void printRow(std::string_view name, const TimeHistory &cpu, const TimeHistory &gpu) {
            std::println("{:<32}{:>30}   {:>30}", name, toText(cpu), toText(gpu));
        }

        [[nodiscard]] static std::string toText(const TimeHistory &times) {
            if (0 == times.Count()) {
                return "-";
            }

            const TimeSummary summary = times.Summarize();

            return std::format("{:.3f} / {:.3f} / {:.3f}", summary.Average, summary.Percentile99, summary.Worst);
        }
    };

} // namespace Sandbox

#endif
