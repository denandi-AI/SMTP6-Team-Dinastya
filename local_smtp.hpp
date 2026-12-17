#pragma once
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <unistd.h>
#include <sys/select.h>
using SOCKET=int;
constexpr int INVALID_SOCKET=-1;
#endif
#include <iostream>
#include <string>
#include <stdexcept>
#include <fstream>
#include <chrono>

namespace lab {
using namespace std;
struct Network {
    Network(){
#ifdef _WIN32
        WSADATA w{};
        if(WSAStartup(MAKEWORD(2,2),&w)) throw runtime_error("Ошибка Winsock");
        SetConsoleOutputCP(CP_UTF8);
#endif
    }
    ~Network(){
#ifdef _WIN32
        WSACleanup();
#endif
    }
};
struct Socket {
    SOCKET id;
    explicit Socket(SOCKET s):id(s){
        if(id==INVALID_SOCKET) throw runtime_error("Ошибка сокета");
    }
    Socket(const Socket&)=delete;
    Socket& operator=(const Socket&)=delete;
    ~Socket(){
#ifdef _WIN32
        closesocket(id);
#else
        close(id);
#endif
    }
};
struct Result {
    string message;
    bool data=false, rejected=false;
};
class Server {
    Socket listener{socket(AF_INET,SOCK_STREAM,0)};
public:
    Server(){
        sockaddr_in a{};
        a.sin_family=AF_INET;
        a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        a.sin_port=htons(2525);
#ifndef _WIN32
        int yes=1;
        setsockopt(listener.id,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes);
#endif
        if(::bind(listener.id,reinterpret_cast<sockaddr*>(&a),sizeof a)
           || listen(listener.id,1))
            throw runtime_error("Порт 2525 занят или недоступен. Закройте второй приёмник.");
    }
    Result receive(bool reject, bool manual=false){
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(listener.id,&readSet);
        timeval wait{manual?300L:12L,0};
        if(select(static_cast<int>(listener.id)+1,&readSet,nullptr,nullptr,&wait)<=0)
            throw runtime_error("Истекло время ожидания клиента");
        Socket peer(accept(listener.id,nullptr,nullptr));
#ifdef _WIN32
        DWORD limit=15000;
#else
        timeval limit{15,0};
#endif
        setsockopt(peer.id,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&limit),sizeof limit);
        auto reply=[&](string line){
            line+="\r\n";
            for(size_t pos=0;pos<line.size();){
#ifdef _WIN32
                const int flags=0;
#else
                const int flags=MSG_NOSIGNAL;
#endif
                auto n=send(peer.id,line.data()+pos,static_cast<int>(line.size()-pos),flags);
                if(n<=0) throw runtime_error("Ошибка ответа");
                pos+=n;
            }
        };
        string buffer;
        auto readLine=[&](){
            for(;;){
                auto end=buffer.find("\r\n");
                if(end!=string::npos){
                    auto line=buffer.substr(0,end);
                    buffer.erase(0,end+2);
                    return line;
                }
                char chunk[8192];
                auto n=recv(peer.id,chunk,sizeof chunk,0);
                if(n<=0 || buffer.size()>65536) throw runtime_error("Сеанс прерван");
                buffer.append(chunk,n);
            }
        };
        Result result;
        reply("220 localhost SMTP");
        int state=0;
        for(int i=0;i<32;++i){
            auto line=readLine();
            if(manual) cout<<line<<endl;
            if(line=="QUIT"){ reply("221 Bye"); return result; }
            if(line.rfind("EHLO ",0)==0 || line.rfind("HELO ",0)==0){
                state=1; reply("250 localhost");
            } else if(state==1 && line.rfind("MAIL FROM:",0)==0){
                state=2; reply("250 OK");
            } else if(state==2 && line.rfind("RCPT TO:",0)==0){
                if(reject){result.rejected=true; reply("550 Recipient rejected");}
                else {state=3; reply("250 OK");}
            } else if(line=="DATA"){
                result.data=true;
                if(state!=3){ reply("503 Bad sequence"); continue; }
                reply("354 Send data");
                for(;;){
                    auto row=readLine();
                    if(row==".") break;
                    if(row.rfind("..",0)==0) row.erase(0,1);
                    result.message+=row+"\r\n";
                    if(result.message.size()>35000000) throw runtime_error("Слишком большое письмо");
                }
                if(manual){
                    auto id=chrono::system_clock::now().time_since_epoch().count();
                    auto path="received-"+to_string(id)+".eml";
                    ofstream out(path,ios::binary);
                    out<<result.message;
                    out.close();
                    if(!out){reply("451 Write error"); throw runtime_error("Ошибка записи");}
                    cout<<"Принято: "<<path<<" ("<<result.message.size()<<" байт)\n";
                }
                reply("250 Accepted"); state=1;
            } else reply("503 Bad sequence");
        }
        throw runtime_error("Слишком много команд");
    }
};
}
