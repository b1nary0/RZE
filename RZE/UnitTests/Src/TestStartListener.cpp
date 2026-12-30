#include <doctest/doctest.h>

#include <iostream>
#include <string>

namespace
{
	// Prints each test case's name as it starts, so a hang or a slow test shows where it is. A listener runs beside
	// whichever reporter is active. run_tests.py reads these lines.
	class TestStartListener final : public doctest::IReporter
	{
	public:
		explicit TestStartListener(const doctest::ContextOptions& options)
			: m_isQuiet(options.quiet)
		{
		}

		void test_case_start(const doctest::TestCaseData& testCase) override
		{
			if (m_isQuiet)
			{
				return;
			}

			// Not to doctest's own stream: with --out, that's the JUnit file. TestMain has std::cout flush every write,
			// and one write keeps the line whole when another thread logs.
			std::cout << "start: " + std::string(testCase.m_name) + "\n";
		}

		void report_query(const doctest::QueryData&) override {}
		void test_run_start() override {}
		void test_run_end(const doctest::TestRunStats&) override {}
		void test_case_reenter(const doctest::TestCaseData&) override {}
		void test_case_end(const doctest::CurrentTestCaseStats&) override {}
		void test_case_exception(const doctest::TestCaseException&) override {}
		void subcase_start(const doctest::SubcaseSignature&) override {}
		void subcase_end() override {}
		void log_assert(const doctest::AssertData&) override {}
		void log_message(const doctest::MessageData&) override {}
		void test_case_skipped(const doctest::TestCaseData&) override {}

	private:
		bool m_isQuiet;
	};
}

DOCTEST_REGISTER_LISTENER("test_start", 1, TestStartListener);
