#include "../tg_hunter_esp32/botfmt.h"
#include <iostream>
int main() {
  std::string t = "1000|Radio A|Song one\n2000|Radio A|Song two\n3000|Chan B|آهنگ سه\n9000|Radio A|Late\nbad line\n";
  auto h = hist_parse(t); std::cout << h.size() << "\n" << hist_stats(h, 10000, 3) << "---\n" << hist_stats(h, 10000, 1) << fmt_dur(93784) << "|" << fmt_ago(5000) << "\n";
}
