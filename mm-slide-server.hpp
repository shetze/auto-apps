#pragma once
#include "mm-slide-renderer.hpp"
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
namespace mm_slide {
// Single in-flight job. Rendering and the controller round trip never block
// the middleware callback, audio/video worker, or Controller drive path.
class Server {
public:
    using Send=std::function<void(const measurement::Request&)>;
    using Reply=std::function<void(Bytes)>;
    explicit Server(std::string directory):directory_(std::move(directory)){}
    ~Server(){stop();}
    void start(Send send){std::lock_guard<std::mutex> l(mutex_);if(worker_.joinable())return;send_=std::move(send);running_=true;worker_=std::thread([this]{loop();});}
    void stop(){ {std::lock_guard<std::mutex> l(mutex_);running_=false;cv_.notify_all();}if(worker_.joinable())worker_.join(); }
    bool submit(Request request,Reply reply){
        std::lock_guard<std::mutex> l(mutex_);if(!running_||busy_||!valid(request))return false;
        busy_=true;job_.reset(new Job{std::move(request),std::move(reply)});cv_.notify_all();return true;
    }
    void receive(measurement::Reply reply){std::lock_guard<std::mutex> l(mutex_);if(running_&&expected_&&reply.token==expected_&&!response_){response_.reset(new measurement::Reply(std::move(reply)));cv_.notify_all();}}
private:
    struct Job{Request request;Reply reply;};
    Bytes work(const Request &r){
        if(r.catalog){try{mm_stream::Catalog c{r.token,1,true,{}};for(auto &name:catalog(directory_))c.entries.push_back({name,false});return mm_stream::encode(c);}catch(const std::exception&){return encode(Failure{r.token,Error::Unavailable});}}
        std::string doc;try{doc=load(directory_,r.id);}catch(const std::exception&){return encode(Failure{r.token,Error::NotFound});}
        try{
            std::vector<measurement::Record> records;
            if(needs_measurements(doc,r)){
                // Distinct request token; never accept an unsolicited or old
                // Controller response as the data source for a new frame.
                measurement::Request q; q.op=measurement::Operation::Get;q.cells=r.cells;
                const auto stamp=std::uint64_t(std::chrono::steady_clock::now().time_since_epoch().count());
                {std::lock_guard<std::mutex> l(mutex_);next_token_=std::max(next_token_+1,stamp);q.token=expected_=next_token_;response_.reset();}
                send_(q);
                std::unique_lock<std::mutex> l(mutex_);
                cv_.wait_for(l,std::chrono::seconds(5),[&]{return !running_||bool(response_);});
                expected_=0;if(!running_||!response_)return encode(Failure{r.token,Error::Timeout});
                if(response_->error!=measurement::Error::None){response_.reset();return encode(Failure{r.token,Error::Measurements});}
                records=std::move(response_->records);response_.reset();l.unlock();
                if(records.size()!=r.cells.size())return encode(Failure{r.token,Error::Measurements});
                for(unsigned i=0;i<records.size();++i)if(records[i].cell!=r.cells[i].cell||(r.cells[i].generation&&records[i].generation!=r.cells[i].generation))return encode(Failure{r.token,Error::Measurements});
            }
            auto b=mm_stream::encode(render(doc,r,records));return b.empty()?encode(Failure{r.token,Error::Template}):b;
        }catch(const std::exception&){return encode(Failure{r.token,Error::Template});}
    }
    void loop(){
        std::unique_lock<std::mutex> l(mutex_);
        while(running_){cv_.wait(l,[&]{return !running_||bool(job_);});if(!running_)break;auto job=std::move(job_);l.unlock();
            auto bytes=work(job->request);l.lock();const bool reply=running_;busy_=false;l.unlock();if(reply)job->reply(std::move(bytes));l.lock();}
        job_.reset();response_.reset();busy_=false;expected_=0;
    }
    const std::string directory_;Send send_;std::mutex mutex_;std::condition_variable cv_;std::thread worker_;
    bool running_=false,busy_=false;std::uint64_t expected_=0,next_token_=0;std::unique_ptr<Job> job_;std::unique_ptr<measurement::Reply> response_;
};
} // namespace mm_slide
