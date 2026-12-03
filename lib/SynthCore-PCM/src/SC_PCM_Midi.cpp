#include <SC_PCM_Midi.h>

void SC_PCM_Midi::setup(SynthCore_PCM *synthcore){
    _synthcore = synthcore;
	for(uint8_t channel = 0; channel < MAX_CHANNELS; channel++){
		for(uint8_t note = 0; note < 128; note++){
			note_channel[channel][note] = 255;
		}
	}
}

int16_t* SC_PCM_Midi::getAudioBuffer(){
  if (!_buffer_index) return _BufferB; 
  else return _BufferA;
}

void SC_PCM_Midi::updateAudioBuffer(){
  int16_t* _current_buffer;
  if (!_buffer_index){_current_buffer = _BufferA;}
  else {_current_buffer = _BufferB;}

  for (int i = 0; i < BUFFER_SIZE; i++){
    _synthcore->stepAudio();
    _current_buffer[i] = _synthcore->master_mix;
    for(uint16_t ch = 0; ch < 16; ch++){channel_TX_buffers[ch][i] = _synthcore->channel_output[ch];}
  }
  _buffer_index = !_buffer_index;
}


uint8_t SC_PCM_Midi::getSIDorFallback(uint8_t SID,bool is_percussion){
    const SampleData* current_array = instruments;
    if (is_percussion) current_array = percussion;
    if (SID > 127) SID = 0;
    if ((current_array + SID)->length != 0) return SID;
    
    uint8_t categoryStart = (SID / 8) * 8;
    uint8_t categoryEnd = categoryStart + 7;

    for (uint8_t i = categoryStart; i <= categoryEnd; i++){
        if (current_array[i].length != 0) return i;
    }

    for (uint8_t i = 0; i < 128; i++){
        if (current_array[i].length != 0) return i;
    }
    return 0;
}

uint8_t SC_PCM_Midi::getUnactiveChannel(uint8_t channel){
    uint8_t _channel = channel;
    uint8_t start_channel = channel;
    while(_synthcore->isChannelActive(channel) and channel_parameters[channel].split_to_channels){
        channel ++;
        if(channel >= MAX_CHANNELS) {return start_channel;}
    }
    return channel;
}

void SC_PCM_Midi::process_time(uint32_t millis){
    current_millis = millis;
    for(uint8_t channel = 0; channel < 16; channel++){
        bool cutoff_exceeded = (current_millis >= channel_parameters[channel].current_pitch_slide_cuttof_ms);
        channel_parameters[channel].cutoff_exceeded = cutoff_exceeded;
        if(channel_parameters[channel].pending_note_off and cutoff_exceeded){
            _synthcore->releaseVoice(slide_vid[channel]);
            slide_vid[channel] = 255;
            channel_parameters[channel].pending_note_off = false;
        }
    }
}

void SC_PCM_Midi::ProcessMidi(MidiMessage msg) {
    MidiChannelParameters parameters = channel_parameters[msg.channel];
    Q_TYPE Q_volume = Q_TYPE(static_cast<float>(msg.data2) / 127.0f);
    bool is_percussion (msg.channel == 9);
    MidiType message = static_cast<MidiType>(msg.type);
    MidiControlChange control = static_cast<MidiControlChange>(msg.data1);

    uint8_t channel = msg.channel;
    if(parameters.split_to_channels){channel = getUnactiveChannel(channel);}
    parameters = channel_parameters[channel];
    uint8_t vid = _synthcore->getVIDByChannel(msg.data1,msg.channel);
    uint8_t latest_vid = _synthcore->isChannelActive(channel);
    SynthCore_PCM::Voice latest_voice = _synthcore->getVoiceInfo(latest_vid);

    switch (message) {
        
        case MidiType::NoteOn:{
            CommandType note_command_action = CommandType::NOTE_ON;

            if(parameters.pitch_slide and latest_vid != 255){
                if(latest_voice.note == msg.data1){note_command_action = CommandType::RETRIGGER_SLIDE;}
                else{note_command_action = CommandType::PITCH_SLIDE;}
            }
            if(channel == 9){note_command_action = CommandType::DRUM_ON;}
            if(msg.data1 == 0){note_command_action = CommandType::NOTE_OFF;}

            switch (note_command_action){
                case CommandType::NOTE_ON:
                    parameters.pending_note_off = false;
                    parameters.start_pitch = msg.data1;
                    slide_vid[channel] = _synthcore->createVoice(instruments + parameters.SampleID,msg.data1,Q_volume,channel,false);
                    break;
                
                case CommandType::NOTE_OFF:{
                    if(vid == 255) break;
                    if(parameters.pitch_slide){
                        parameters.pending_note_off = true;
                        parameters.current_pitch_slide_cuttof_ms =
                            current_millis + parameters.pitch_slide_cuttof_ms;
                        break;
                    }

                    _synthcore->releaseVoice(vid);
                    note_channel[msg.channel][msg.data1] = 255;
                    slide_vid[channel] = 255;
                    break;
                }

                case CommandType::PITCH_SLIDE:
                    parameters.pending_note_off = false;
                    parameters.current_pitch_slide_cuttof_ms = current_millis + parameters.pitch_slide_cuttof_ms;
                    _synthcore->slideVoice(latest_vid, msg.data1, parameters.pitch_slide_ms);
                    break;
                
                case CommandType::RETRIGGER_SLIDE:
                    parameters.pending_note_off = false;
                    parameters.current_pitch_slide_cuttof_ms = current_millis + parameters.pitch_slide_cuttof_ms;
                    parameters.start_pitch = msg.data1;
                    _synthcore->releaseVoice(latest_vid);
                    slide_vid[channel] = _synthcore->createVoice(instruments + parameters.SampleID, msg.data1, Q_volume, channel, false);
                    break;
                case CommandType::DRUM_ON:
                    _synthcore->createVoice(percussion + getSIDorFallback(msg.data1,true),msg.data1,Q_volume,msg.channel,true);
                    break;
                
                default:
                    break;
                }
                note_channel[msg.channel][msg.data1] = channel; // for channel splitting
            break;
        }
        
        case MidiType::NoteOff:{
                    if(vid == 255) break;
                    if(parameters.pitch_slide){
                        parameters.pending_note_off = true;
                        parameters.current_pitch_slide_cuttof_ms =
                            current_millis + parameters.pitch_slide_cuttof_ms;
                        break;
                    }

                    _synthcore->releaseVoice(vid);
                    note_channel[msg.channel][msg.data1] = 255;
                    slide_vid[channel] = 255;
                    break;
                }
        case MidiType::ProgramChange:
                    if(parameters.override_parameters.instrument_override) break;
                    parameters.SampleID = msg.data1;
                    break;

        case MidiType::ControlChange: {
            switch (control)
                {
                case MidiControlChange::DamperPedal:
                    if(parameters.override_parameters.sustain_override) break;
                    parameters.parameters.sustain = (msg.data2 >= 64);
                    break;
                
                case MidiControlChange::ChannelVolumeMSB:
                    if(parameters.override_parameters.volume_override) break;
                    parameters.parameters.volume = Q_volume;
                    break;
                case MidiControlChange::SoundController7: //vibrato rate
                    if(parameters.override_parameters.vibrato_frequency_override) break;
                    parameters.parameters.vibrato_frequency = static_cast<float>(msg.data2) / 127.0f * parameters.max_lfo_herz;
                    break;
                case MidiControlChange::SoundController8:
                    if(parameters.override_parameters.vibrato_range_override) break;
                    parameters.parameters.vibrato_range = Q_TYPE(static_cast<float>(msg.data2) / 127.0f) * parameters.max_lfo_semitone_range;
                    break;
                
                default:
                    break;
                }
                break;
            }

        case MidiType::PitchBend:{
            int16_t offset = msg.getPitchBend(); 
            parameters.parameters.pitch_bend = Q_TYPE(static_cast<float>(offset) / 8192.0f * 2.0f);
            break;
        }

        default:
            break;
        }
    SetChannelParameters(false,channel,parameters);
}



void SC_PCM_Midi::SetChannelParameters(bool is_override, uint8_t channel, MidiChannelParameters parameters){
    parameters.SampleID = getSIDorFallback(parameters.SampleID,(channel == 9));
    channel_parameters[channel] = parameters;
    _synthcore->setChannelParameters(channel, parameters.parameters);
}

SC_PCM_Midi::MidiChannelParameters SC_PCM_Midi::GetChannelParameters(uint8_t channel){
    return channel_parameters[channel];
}

void SC_PCM_Midi::setSamplePointers(const SampleData* inst, const SampleData* perc) {
    instruments = inst;
    percussion = perc;
}