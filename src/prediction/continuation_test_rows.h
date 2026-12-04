// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
// Rows for the prediction tests (prediction::SetBuiltInRowsForTest): the tests
// check the decoder, not the generated tables, so they do not depend on them.
#ifndef MOZC_PREDICTION_CONTINUATION_TEST_ROWS_H_
#define MOZC_PREDICTION_CONTINUATION_TEST_ROWS_H_

namespace mozc::prediction {

inline constexpr char kContinuationTestRows[] =
    "assoc\t小沢健二\tアルバム\t40\n"
    "assoc\t小沢健二\t音楽活動\t38\n"
    "assoc\t小沢健二\tシングル\t36\n"
    "assoc\t小沢健二\t出演\t34\n"
    "assoc\t小沢健二\t活動\t32\n"
    "assoc\t小沢健二\tライブ\t30\n"
    "assoc\t小沢健二\t作品\t28\n"
    "assoc\t小沢健二\tツアー\t23\n"
    "assoc\tサッカー\tボール\t90\n"
    "assoc\tサッカー\tゴール\t85\n"
    "assoc\tサッカー\tチーム\t80\n"
    "assoc\tサッカー\t試合\t75\n"
    "assoc\tサッカー\t選手\t70\n"
    "assoc\tサッカー\t監督\t65\n"
    "assoc\tサッカー\tワールドカップ\t60\n"
    "assoc\tサッカー\t日本代表\t55\n"
    "assoc\tゴール\tボール\t60\n"
    "assoc\tゴール\tチーム\t50\n"
    "assoc\tゴール\t試合\t45\n"
    "assoc\t試合\t選手\t50\n"
    "assoc\t試合\t監督\t45\n"
    "assoc\t試合\tチーム\t45\n";

}  // namespace mozc::prediction

#endif  // MOZC_PREDICTION_CONTINUATION_TEST_ROWS_H_
