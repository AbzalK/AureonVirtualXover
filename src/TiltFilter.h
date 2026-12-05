#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <numbers>

// Log-frequency tilt with smooth edge limiting to approximately +/-amount dB.
// The 1 kHz pivot stays at zero. Fit the digital response at each rate.
class TiltFilter {
    static constexpr size_t Sections=16;
    static constexpr int Interval=64;
    struct Coeff { double b0=1,b1=0,a1=0; };
    struct Shape { std::array<double,Sections> k{},weight{}; double rate=0; };
    struct Response {
        std::array<Coeff,Sections> coefficients{};
        double trim=1;
    };
    std::atomic<float>& setting_;
    Shape shape_;
    Response current_,step_;
    std::array<std::array<double,2>,Sections> state_{};
    double amount_=0,smooth_=0;
    int remaining_=0;

    static Coeff Shelf(double k,double amount) {
        const double g=std::pow(10.,amount/20),den=1+k*g;
        return {(g+k)/den,(k-g)/den,(k*g-1)/den};
    }
    static double Gain(const Coeff& c,std::complex<double> z) {
        return std::abs((c.b0+c.b1*z)/(1.+c.a1*z));
    }
    static Shape Design(double rate) {
        Shape shape;shape.rate=rate;
        for(size_t i=0;i<Sections;++i) {
            const double frequency=5*std::pow(rate*.49/5,double(i)/(Sections-1));
            shape.k[i]=std::tan(std::numbers::pi*frequency/rate);
        }
        // Least-squares fit of infinitesimal shelf responses relative to 1 kHz.
        // Small section gains keep the finite-gain response close to this basis.
        std::array<std::array<double,Sections+1>,Sections> matrix{};
        const auto pivot=std::polar(1.,-2*std::numbers::pi*1000/rate);
        std::array<Coeff,Sections> basis;
        std::array<double,Sections> pivotDb{};
        for(size_t i=0;i<Sections;++i) {
            basis[i]=Shelf(shape.k[i],.001);
            pivotDb[i]=20*std::log10(Gain(basis[i],pivot));
        }
        for(int sample=0;sample<320;++sample) {
            // Include the out-of-band plateaus rather than extrapolating the fit.
            const double frequency=std::pow(rate*.5,sample/319.);
            const auto z=std::polar(1.,-2*std::numbers::pi*frequency/rate);
            const double x=std::log10(frequency/1000);
            const double target=x/std::pow(1+std::pow(x,8),.125);
            std::array<double,Sections> row{};
            for(size_t i=0;i<Sections;++i)row[i]=(20*std::log10(Gain(basis[i],z))-pivotDb[i])/.001;
            for(size_t i=0;i<Sections;++i) {
                matrix[i][Sections]+=row[i]*target;
                for(size_t j=0;j<Sections;++j)matrix[i][j]+=row[i]*row[j];
            }
        }
        // Ridge regularization limits cancelling gains at the band edges.
        for(size_t i=0;i<Sections;++i)matrix[i][i]+=1e-5;
        for(size_t i=0;i<Sections;++i) {
            size_t best=i;
            for(size_t j=i+1;j<Sections;++j)if(std::abs(matrix[j][i])>std::abs(matrix[best][i]))best=j;
            std::swap(matrix[i],matrix[best]);
            const double divisor=matrix[i][i];
            for(auto& value:matrix[i])value/=divisor;
            for(size_t j=0;j<Sections;++j)if(j!=i) {
                const double factor=matrix[j][i];
                for(size_t k=0;k<=Sections;++k)matrix[j][k]-=factor*matrix[i][k];
            }
        }
        for(size_t i=0;i<Sections;++i)shape.weight[i]=matrix[i][Sections];
        return shape;
    }
    static Response Configure(const Shape& shape,double amount) {
        Response response;
        const auto pivot=std::polar(1.,-2*std::numbers::pi*1000/shape.rate);
        for(size_t i=0;i<Sections;++i) {
            response.coefficients[i]=Shelf(shape.k[i],shape.weight[i]*amount);
            response.trim/=Gain(response.coefficients[i],pivot);
        }
        return response;
    }
public:
    TiltFilter(std::atomic<float>& setting,double rate):setting_(setting),shape_(Design(rate)),
        amount_(std::clamp(double(setting.load()),-3.,3.)),smooth_(1-std::exp(-Interval/(rate*.02))) {
        current_=Configure(shape_,amount_);
    }
    std::array<float,2> Process(float left,float right) {
        if(remaining_==0) {
            const double target=std::clamp(double(setting_.load()),-3.,3.);
            amount_+=(target-amount_)*smooth_;
            if(std::abs(target-amount_)<1e-10)amount_=target;
            const auto next=Configure(shape_,amount_);
            for(size_t i=0;i<Sections;++i) {
                const auto& a=current_.coefficients[i];const auto& b=next.coefficients[i];
                step_.coefficients[i]={(b.b0-a.b0)/Interval,(b.b1-a.b1)/Interval,(b.a1-a.a1)/Interval};
            }
            step_.trim=(next.trim-current_.trim)/Interval;
            remaining_=Interval;
        }
        --remaining_;
        std::array<double,2> out{left,right};
        for(size_t i=0;i<Sections;++i) {
            auto& c=current_.coefficients[i];const auto& delta=step_.coefficients[i];
            c.b0+=delta.b0;c.b1+=delta.b1;c.a1+=delta.a1;
            for(size_t channel=0;channel<2;++channel) {
                const double input=out[channel],y=c.b0*input+state_[i][channel];
                state_[i][channel]=c.b1*input-c.a1*y;
                if(std::abs(state_[i][channel])<1e-30)state_[i][channel]=0;
                out[channel]=y;
            }
        }
        current_.trim+=step_.trim;
        return {static_cast<float>(out[0]*current_.trim),static_cast<float>(out[1]*current_.trim)};
    }
    static double Magnitude(double rate,double hz,double amount) {
        // The graph evaluates hundreds of points per paint: fit/configure once.
        thread_local Shape cachedShape;
        thread_local Response cachedResponse;
        thread_local double cachedAmount=100;
        amount=std::clamp(amount,-3.,3.);
        if(cachedShape.rate!=rate) {cachedShape=Design(rate);cachedAmount=100;}
        if(cachedAmount!=amount) {cachedResponse=Configure(cachedShape,amount);cachedAmount=amount;}
        const auto z=std::polar(1.,-2*std::numbers::pi*hz/rate);
        double magnitude=cachedResponse.trim;
        for(const auto& c:cachedResponse.coefficients)magnitude*=Gain(c,z);
        return magnitude;
    }
};
