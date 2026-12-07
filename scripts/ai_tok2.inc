static bool AiIsStopword(const std::string& w) {
    static const char* sw[] = { "a","an","the","and","or","but","if","then","than","so","because",
        "as","of","to","in","on","at","by","for","with","from","about","into","over","after",
        "before","between","out","off","up","down","again","further","once","here","there",
        "all","any","both","each","few","more","most","other","some","such","no","nor","not",
        "only","own","same","too","very","can","cannot","could","should","shall","will","would",
        "may","might","must","do","does","did","doing","done","have","has","had","having","be",
        "is","are","was","were","been","being","am","it","its","this","that","these","those",
        "i","me","my","we","our","you","your","he","him","his","she","her","they","them",
        "their","what","which","who","whom","whose","when","where","why","how" };
    for (const char* s : sw) if (w == s) return true;
    return false;
}
static void AiQueryTerms(const std::string& q, std::vector<std::string>& terms) {
    terms.clear();
    std::string cur;
    auto push = [&]() {
        if (cur.size() >= 2 && !AiIsStopword(cur) && terms.size() < 24) {
            bool dup = false;
            for (auto& t : terms) if (t == cur) { dup = true; break; }
            if (!dup) terms.push_back(cur);
        }
        cur.clear();
    };
    for (size_t i = 0; i < q.size(); ) {
        unsigned char u = (unsigned char)q[i];
        int len = 0;
        unsigned cp = AiUtf8Cp(q, i, len);
        if (u < 0x80) {
            if (isalnum(u)) cur += (char)tolower(u);
            else push();
            i++;
            continue;
        }
        if (AiCpSplits(cp)) push();       // the same split rule AiWordize runs:
        else cur.append(q, i, (size_t)len);  // a question mark must not ride into
        i += (size_t)len;                    // the last word it lands on
    }
    push();
}
