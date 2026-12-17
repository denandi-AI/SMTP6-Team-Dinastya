#include "local_smtp.hpp"
#include <sstream>
#include <filesystem>
#include <future>
#include <vector>
using namespace std;
namespace fs=std::filesystem;
int clientEntry();

void expect(bool ok,const string& reason){
    if(!ok) throw runtime_error(reason);
}
string decode(const string& s){
    const string chars="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    string data;
    unsigned bits=0;
    int count=0;
    for(char ch:s){
        if(ch=='=') break;
        if(ch=='\r'||ch=='\n') continue;
        auto k=chars.find(ch);
        expect(k!=string::npos,"Ошибка Base64");
        bits=(bits<<6)|static_cast<unsigned>(k);
        count+=6;
        if(count>=8){ count-=8; data+=static_cast<char>((bits>>count)&255); }
    }
    return data;
}
string between(const string& s,const string& left,const string& right){
    auto start=s.find(left);
    expect(start!=string::npos,"Нет поля "+left);
    start+=left.size();
    auto stop=s.find(right,start);
    expect(stop!=string::npos,"Нет конца поля "+left);
    return s.substr(start,stop-start);
}
// Разбор ожидаемого формата писем клиента, а не произвольных EML.
void verify(const string& mail,const string& txt,const string& bytes){
    expect(decode(between(mail,"Subject: =?UTF-8?B?","?="))=="ЛР 6 — тест","Тема");
    string boundary=between(mail,"boundary=","\r\n");
    if(!boundary.empty() && boundary.front()=='"') boundary=boundary.substr(1,boundary.size()-2);
    string mark="--"+boundary;
    vector<string> chunks;
    size_t pos=mail.find(mark);
    while(pos!=string::npos && mail.compare(pos+mark.size(),2,"--")!=0){
        pos+=mark.size()+2;
        auto next=mail.find("\r\n"+mark,pos);
        expect(next!=string::npos,"Разделитель MIME");
        chunks.push_back(mail.substr(pos,next-pos));
        pos=next+2;
    }
    expect(chunks.size()==3,"Количество частей MIME");
    vector<string> expected={"Проверка SMTP.\r\nВторая строка.\r\n",txt,bytes};
    for(size_t i=0;i<3;i++){
        auto cut=chunks[i].find("\r\n\r\n");
        expect(cut!=string::npos,"Заголовки MIME");
        if(i) expect(between(chunks[i],"filename=\"","\"")==
                     (i==1?"example.txt":"data.bin"),"Имя файла");
        expect(decode(chunks[i].substr(cut+4))==expected[i],"Содержимое части "+to_string(i));
    }
}
struct TestDir {
    fs::path old=fs::current_path();
    fs::path folder=fs::temp_directory_path()/("SMTP6-"+to_string(chrono::steady_clock::now().time_since_epoch().count()));
    TestDir(){
        expect(fs::create_directory(folder),"Временная папка");
        fs::current_path(folder);
    }
    ~TestDir(){
        error_code ec;
        fs::current_path(old,ec);
        fs::remove_all(folder,ec);
    }
};
int main(){
    try{
        lab::Network net;
        lab::Server server;
        TestDir temp;
        string text="Пример вложения\r\n", bytes;
        for(int i=0;i<256;i++) bytes+=static_cast<char>(i);
        ofstream("example.txt",ios::binary)<<text;
        ofstream("data.bin",ios::binary)<<bytes;
        for(bool reject:{false,true}){
            auto receiving=async(launch::async,[&server,reject]{return server.receive(reject);});
            istringstream input("1\ndata.bin\n\n1\n");
            ostringstream errors,output;
            auto in=cin.rdbuf(input.rdbuf());
            auto err=cerr.rdbuf(errors.rdbuf());
            auto out=cout.rdbuf(output.rdbuf());
            int status=clientEntry();
            cin.rdbuf(in); cerr.rdbuf(err); cout.rdbuf(out);
            auto result=receiving.get();
            if(!reject){
                expect(status==0 && result.data,"Передача письма: "+errors.str());
                verify(result.message,text,bytes);
                cout<<"OK: русская тема, текст и два вложения\n";
            } else {
                expect(status!=0 && errors.str().find("550")!=string::npos &&
                       result.rejected && !result.data,"Обработка отказа 550");
                cout<<"OK: отказ 550 без передачи DATA\n";
            }
        }
    } catch(const exception& e){ cerr<<"FAIL: "<<e.what()<<'\n'; return 1; }
}
