#include <ctime>
#include <curl/curl.h>
#include <filesystem>
#include <iostream>
#include <memory>
#include <fstream>
#include <string>
#include <vector>
#include <stdexcept>
#include <regex>
#include <algorithm>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <termios.h>
#include <unistd.h>
#endif
using namespace std;
namespace fs = std::filesystem;

string ask(const string& label) {
    cout << label << flush;
    string s;
    if (!getline(cin,s)) throw runtime_error("Ввод прерван");
    return s;
}
string password() {
#ifdef _WIN32
    HANDLE h=GetStdHandle(STD_INPUT_HANDLE);
    DWORD old;
    if (!GetConsoleMode(h,&old) || !SetConsoleMode(h,old & ~ENABLE_ECHO_INPUT))
        throw runtime_error("Запустите программу в консоли");
    auto restore=[&]{ SetConsoleMode(h,old); };
#else
    termios old{};
    if (tcgetattr(0,&old)) throw runtime_error("Нужен терминал");
    auto t=old; t.c_lflag &= ~ECHO;
    if (tcsetattr(0,TCSANOW,&t)) throw runtime_error("Ошибка консоли");
    auto restore=[&]{ tcsetattr(0,TCSANOW,&old); };
#endif
    string s;
    try { s=ask("Пароль приложения (скрыт): "); }
    catch (...) { restore(); throw; }
    restore(); cout << '\n';
    if (s.empty()) throw runtime_error("Пустой пароль");
    return s;
}

string address(string s) {
    static const regex pattern(R"([a-zA-Z0-9_+%-]+(\.[a-zA-Z0-9_+%-]+)*@[a-zA-Z0-9-]+(\.[a-zA-Z0-9-]+)+)");
    if (!regex_match(s,pattern)) throw runtime_error("Проверьте адрес почты");
    return s;
}
// RFC 2047: кодируем тему UTF-8 блоками, не разрезая символы.
string subjectHeader(const string& s) {
    const string abc="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    string out="Subject: ";
    for (size_t i=0;i<s.size();) {
        size_t end=min(i+42,s.size());
        while (end<s.size() && (s[end]&192)==128) --end;
        if(end<=i) throw runtime_error("Неверная кодировка");
        if(i) out+=" ";
        out+="=?UTF-8?B?";
        while(i<end) {
            size_t n=end-i;
            unsigned x=(unsigned char)s[i++]<<16;
            if(n>1) x|=(unsigned char)s[i++]<<8;
            if(n>2) x|=(unsigned char)s[i++];
            out+=abc[x>>18]; out+=abc[(x>>12)&63];
            out+=n>1?abc[(x>>6)&63]:'=';
            out+=n>2?abc[x&63]:'=';
        }
        out+="?=";
    }
    if(out.size()>990) throw runtime_error("Слишком длинная тема");
    return out;
}

void check(CURLcode c) {
    if(c!=CURLE_OK) throw runtime_error(curl_easy_strerror(c));
}
struct List {
    curl_slist* p=nullptr;
    void add(const string& s) {
        auto q=curl_slist_append(p,s.c_str());
        if(!q) throw bad_alloc();
        p=q;
    }
    ~List(){ curl_slist_free_all(p); }
    List()=default;
    List(const List&)=delete;
    List& operator=(const List&)=delete;
};
// Только имена разрешённых команд и коды. Не выводим данные AUTH.
int trace(CURL*,curl_infotype type,char* buf,size_t n,void*) {
    string s(buf,n);
    if(type==CURLINFO_HEADER_IN && n>=3)
        cout<<"Сервер   "<<s.substr(0,3)<<'\n';
    if(type==CURLINFO_HEADER_OUT)
        for(string cmd:{"HELO","EHLO","STARTTLS","AUTH","MAIL","RCPT","DATA","QUIT"})
            if(s.substr(0,s.find_first_of(" \r\n"))==cmd)
                cout<<"Клиент   "<<cmd<<'\n';
    return 0;
}
struct Letter {
    string from,to,subject,body;
    vector<fs::path> files;
};
void sendLetter(const Letter& m,const string& url,bool local) {
    List headers,recipients;
    unique_ptr<CURL,decltype(&curl_easy_cleanup)> client(curl_easy_init(),curl_easy_cleanup);
    auto c=client.get();
    if(!c) throw bad_alloc();
    unique_ptr<curl_mime,decltype(&curl_mime_free)> mime(curl_mime_init(c),curl_mime_free);
    if(!mime) throw bad_alloc();
    auto addPart=[&](){
        auto p=curl_mime_addpart(mime.get());
        if(!p) throw bad_alloc();
        return p;
    };
    auto text=addPart();
    check(curl_mime_data(text,m.body.data(),m.body.size()));
    check(curl_mime_type(text,"text/plain; charset=UTF-8"));
    check(curl_mime_encoder(text,"base64"));
    size_t remaining=20*1024*1024;
    for(const auto& path:m.files) {
        if(!fs::is_regular_file(path)) throw runtime_error("Файл не найден");
        auto size=fs::file_size(path);
        if(size>remaining) throw runtime_error("Вложения превышают 20 МиБ");
        remaining-=size;
        ifstream f(path,ios::binary);
        string data(static_cast<size_t>(size),'\0');
        if(!f.read(data.data(),static_cast<streamsize>(size)))
            throw runtime_error("Не удалось прочитать файл");
        auto part=addPart();
        check(curl_mime_data(part,data.data(),data.size()));
        check(curl_mime_type(part,"application/octet-stream"));
        check(curl_mime_encoder(part,"base64"));
        string name=path.filename().u8string();
        if(name.find_first_of("\r\n")!=string::npos) throw runtime_error("Недопустимое имя файла");
        check(curl_mime_filename(part,name.c_str()));
    }
    time_t now=time(nullptr);
    tm utc{};
#ifdef _WIN32
    gmtime_s(&utc,&now);
#else
    gmtime_r(&now,&utc);
#endif
    char date[80]{};
    strftime(date,sizeof(date),"Date: %a, %d %b %Y %H:%M:%S +0000",&utc);
    headers.add(date);
    headers.add("From: <"+m.from+">");
    headers.add("To: <"+m.to+">");
    headers.add(subjectHeader(m.subject));
    headers.add("X-Mailer: SMTP6");
    recipients.add("<"+m.to+">");
    check(curl_easy_setopt(c,CURLOPT_URL,url.c_str()));
    check(curl_easy_setopt(c,CURLOPT_MAIL_FROM,m.from.c_str()));
    check(curl_easy_setopt(c,CURLOPT_MAIL_RCPT,recipients.p));
    check(curl_easy_setopt(c,CURLOPT_HTTPHEADER,headers.p));
    check(curl_easy_setopt(c,CURLOPT_MIMEPOST,mime.get()));
    check(curl_easy_setopt(c,CURLOPT_PROXY,""));
    check(curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,20L));
    check(curl_easy_setopt(c,CURLOPT_TIMEOUT,120L));
    check(curl_easy_setopt(c,CURLOPT_DEBUGFUNCTION,trace));
    check(curl_easy_setopt(c,CURLOPT_VERBOSE,1L));
    if(!local) {
        check(curl_easy_setopt(c,CURLOPT_USE_SSL,(long)CURLUSESSL_ALL));
        check(curl_easy_setopt(c,CURLOPT_USERNAME,m.from.c_str()));
        check(curl_easy_setopt(c,CURLOPT_PASSWORD,password().c_str()));
    }
    auto rc=curl_easy_perform(c);
    long code=0;
    curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&code);
    if(rc!=CURLE_OK || code!=250)
        throw runtime_error("SMTP "+to_string(code)+" / "+curl_easy_strerror(rc));
    cout<<"250 — сервер принял письмо.\n";
}
void run() {
    string mode=ask("1 — локальный тест, 2 — STARTTLS (587), 3 — TLS (465): ");
    bool local=mode=="1";
    if(!local && mode!="2" && mode!="3") throw runtime_error("Нет такого режима");
    string url="smtp://127.0.0.1:2525";
    Letter m;
    if(local) {
        m={"student@example.test","teacher@example.test","ЛР 6 — тест",
           "Проверка SMTP.\r\nВторая строка.\r\n",{"example.txt"}};
    } else {
        string host=ask("SMTP-сервер (только имя): ");
        if(!regex_match(host,regex("[A-Za-z0-9.-]+"))) throw runtime_error("Проверьте имя сервера");
        url=mode=="2"?"smtp://"+host+":587":"smtps://"+host+":465";
        m.from=address(ask("От кого (логин): "));
        m.to=address(ask("Кому: "));
        m.subject=ask("Тема: ");
        cout<<"Текст письма. Для завершения введите точку на отдельной строке.\n";
        for(;;) {
            auto line=ask("");
            if(line==".") break;
            m.body+=line+"\r\n";
        }
    }
    for(;;) {
        string path=ask("Путь к вложению (Enter — закончить): ");
        if(path.empty()) break;
        if(path.size()>1 && path.front()=='"' && path.back()=='"')
            path=path.substr(1,path.size()-2);
        m.files.push_back(fs::u8path(path));
    }
    cout<<m.from<<" -> "<<m.to<<"\nТема: "<<m.subject<<'\n';
    for(auto& path:m.files) cout<<" + "<<path.filename().u8string()<<'\n';
    if(ask("Отправить? 1 — да, Enter — отмена: ")=="1")
        sendLetter(m,url,local);
    else cout<<"Отменено.\n";
}
int main() {
#ifdef _WIN32
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);
#endif
    if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK) return 1;
    int result=0;
    try { run(); }
    catch(const exception& e){ cerr<<"Ошибка: "<<e.what()<<'\n'; result=1; }
    curl_global_cleanup();
    return result;
}
